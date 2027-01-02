#include "Platform/SA/VehicleFeatures.h"
#include "Platform/SA/Host.h"
#include "Core/Game.h"
#include "Core/GameResources.h"
#include "Platform/SA/Addresses.h"
#include "Installer/VehicleConverter.h"

namespace stories::sa
{
    namespace
    {
        // SA 1.0 US compares the low word of the model index in these dispatches.
        // Keep every other index (including invalid 0xffff) an identity mapping.
        extern "C"
        {
            __attribute__((used)) uint16_t StoriesVehicleRoles[65536];
            __attribute__((used)) bool StoriesSourceFlags[65536];
            __attribute__((used)) extern const float StoriesWideRear = 1.15f;
            __attribute__((used)) uintptr_t StoriesOriginalFront, StoriesOriginalRear, StoriesOriginalHeat;
        }
        // SLUS-21423 0x122B5C: only Police, Enforcer and Rhino start locked.
        // The FBI car is still a law enforcement vehicle for every other check.
        constexpr bool StartsLocked(int source)
        {
            return source == 157 || source == 158 || source == 162;
        }
        static_assert(StartsLocked(157) && StartsLocked(158) && StartsLocked(162));
        static_assert(!StartsLocked(148) && !StartsLocked(159) && !StartsLocked(163));

        std::map<int, bool> lcsInitialLocks;
        int lcsInjection = -1;

        constexpr uintptr_t GetAdhesiveLimit = 0x55EB50, GetWetMultiplier = 0x55E600, GetAdhesionGroup = 0x55E5C0;
        constexpr uintptr_t HasFrontDrive = 0x6A0480, HasRearDrive = 0x6A04B0;

        // SA looks up the donor ID again in the global handling table.
        // The private transmission already holds the active Stories drive type.
        // SALF's CHandlingHook looks up the original by return address.
        // Tail-jump on non-Stories vehicles so that address stays intact.
#define DRIVE_AXLE(excluded, original) \
    "movl -0x12c(%ebp), %edx\nmovzwl 0x22(%edx), %eax\n" \
    "cmpw _StoriesVehicleRoles(,%eax,2), %ax\nje 1f\n" \
    "movl 0x384(%edx), %eax\ncmpb $" excluded ", 0x74(%eax)\nsetne %al\nret $4\n" \
    "1: jmp *_StoriesOriginal" original
        __attribute__((naked)) void CarFrontDrive() { __asm__(DRIVE_AXLE("0x52", "Front")); } // R
        __attribute__((naked)) void CarRearDrive() { __asm__(DRIVE_AXLE("0x46", "Rear")); }   // F
        __attribute__((naked)) void CarRearHeat() { __asm__(DRIVE_AXLE("0x46", "Heat")); }
#undef DRIVE_AXLE

        const CGameResources* TyreResources(const u8* car)
        {
            const auto model = *reinterpret_cast<const uint16_t*>(car + addr::EntityModelOffset);
            if (StoriesVehicleRoles[model] == model)
                return nullptr;
            const auto* resources = CGameResources::Current();
            return resources && resources->m_TyreLimits[0] > 0.f ? resources : nullptr;
        }

        unsigned SurfaceGroup(void* table, unsigned surface)
        {
            return reinterpret_cast<unsigned(__thiscall*)(void*, unsigned)>(GetAdhesionGroup)(table, surface);
        }

        // CAutomobile and CBike also query a synthetic wheelbase/tarmac
        // contact for the speed-dependent steering cap. Never use the last
        // tyre's ground material for that query.
        extern "C" __attribute__((used)) float __fastcall StoriesAdhesion(void* table, const u8* car,
                                                                         const u8* contact)
        {
            if (const auto* resources = TyreResources(car))
            {
                const auto group = SurfaceGroup(table, contact[addr::ContactSurfaceB]);
                if (group < resources->m_TyreLimits.size())
                    return resources->m_TyreLimits[group];
            }
            return reinterpret_cast<float(__thiscall*)(void*, const u8*)>(GetAdhesiveLimit)(table, contact);
        }

        // SLUS-21423 0x1F3000 and SLUS-21590 0x36C5B8, after COL3 material translation.
        constexpr float WetGrip(unsigned surface, unsigned group, float wet)
        {
            if (group == 4)
                return 1.f + .5f * wet;
            if (group == 5 || surface == 6) // Water and gravel
                return 1.f;
            if (group == 2 || surface == 25 || surface == 41 || surface == 61)
                return 1.f - .2f * wet; // Road, dry mud, hedge and cardboard
            return 1.f - .3f * wet;
        }

        extern "C" __attribute__((used)) float __fastcall StoriesWetGrip(void* table, const u8* car,
                                                                        unsigned surface)
        {
            const auto* resources = TyreResources(car);
            if (!resources)
                return reinterpret_cast<float(__thiscall*)(void*, unsigned)>(GetWetMultiplier)(table, surface);
            const auto group = SurfaceGroup(table, surface);
            float grip = WetGrip(surface, group, *reinterpret_cast<const float*>(addr::WetRoads));
            const auto model = *reinterpret_cast<const uint16_t*>(car + addr::EntityModelOffset);
            if (group > 2 && StoriesSourceFlags[model] && *reinterpret_cast<const int*>(car + addr::VehicleType) == 0)
            {
                // SA applies a further bonus to every loose surface after this call.
                // VCS 0x15352C/0x153568 only boosts sand and wet groups. LCS
                // 0x13BEC4 applies spring loading without this bonus.
                const auto flags = *reinterpret_cast<const u32*>(car + addr::VehicleHandlingFlags);
                const bool sand = group >= 4 && resources->m_Manifest.m_Story == eStory::VCS;
                if (flags & 0x200000)
                    grip *= (sand ? 2.5f : 1.f) / 1.4f;
                else if (flags & 0x100000)
                    grip *= (sand ? 1.15f : 1.f) / 1.15f;
            }
            return grip;
        }

        // Preserve SA's thiscall ECX and stack argument. Pass the current
        // vehicle in EDX, including when different wheels touch different ground.
        __attribute__((naked)) void CarAdhesion()
        {
            __asm__("movl -0x12c(%ebp), %edx\njmp \"@StoriesAdhesion@12\"");
        }
        __attribute__((naked)) void CarWetGrip()
        {
            __asm__("movl -0x12c(%ebp), %edx\njmp \"@StoriesWetGrip@12\"");
        }
        __attribute__((naked)) void ControlAdhesion()
        {
            __asm__("movl %esi, %edx\njmp \"@StoriesAdhesion@12\"");
        }
        __attribute__((naked)) void BikeWetGrip()
        {
            __asm__("movl %esi, %edx\njmp \"@StoriesWetGrip@12\"");
        }

        using DamageParticles = void(__thiscall*)(u8*);
        DamageParticles damageParticles;

        void __fastcall AddDamageParticles(u8* car, void*)
        {
            using namespace addr;
            damageParticles(car);
            auto* fx = *reinterpret_cast<void**>(car + CVehicleFeatures::OverheatParticle);
            if (!fx || *reinterpret_cast<int*>(car + VehicleSubType) != 0)
                return;
            const auto model = *reinterpret_cast<uint16_t*>(car + EntityModelOffset);
            if (model == StoriesVehicleRoles[model])
                return;
            const auto* info = host::ModelInfo(model);
            const auto* points = *reinterpret_cast<const CVector* const*>(info + CVehicleFeatures::VehicleStructure);
            const auto* matrix = *reinterpret_cast<const float* const*>(car + PlaceableMatrix);
            const auto* bounds = *reinterpret_cast<const CVector* const*>(info + 0x14);
            if (!matrix || !bounds || !points || points[7].x || points[7].y || points[7].z)
                return; // Keep an explicit SA engine dummy supplied by a mod.

            // SLUS-21590 0x140B28 and SLUS-21423 0x12EB50. The bonnet
            // displaces the emitter from the right headlight. Only LCS
            // overrides this position for its rear-engined BF Injection.
            CVector pos = points[0];
            if (model == lcsInjection)
                pos = {.3f, -1.5f, -.1f};
            else
            {
                const auto bonnet = car[AutomobileDoorStatus];
                if (bonnet < 2)
                    pos = pos - CVector{.1f, .1f, 0.f};
                else if (bonnet < 4)
                    pos = pos - CVector{.5f, .3f, 0.f};
                const auto& speed = *reinterpret_cast<const CVector*>(car + MoveSpeedOffset);
                const float forward = speed.x * matrix[4] + speed.y * matrix[5] + speed.z * matrix[6];
                pos.z += .4f * (bounds[1].z - pos.z) * forward;
            }
            // The original adds 0.15 along world Z. SA's emitter is local.
            pos = pos + CVector{matrix[2], matrix[6], matrix[10]} * .15f;
            constexpr uintptr_t SetOffsetPos = 0x4AA660;
            reinterpret_cast<void(__thiscall*)(void*, const CVector&)>(SetOffsetPos)(fx, pos);
        }

        bool __fastcall InitialPoliceLock(const u8* car, void*)
        {
            const auto model = *reinterpret_cast<const uint16_t*>(car + addr::EntityModelOffset);
            if (const auto it = lcsInitialLocks.find(model); it != lcsInitialLocks.end())
                return it->second;
            return reinterpret_cast<bool(__thiscall*)(const u8*)>(CVehicleFeatures::PoliceCheck)(car);
        }

        using Convert = bool(__cdecl*)(u8*, int, int);
        Convert convert;

        using MoveComponent = bool(__thiscall*)(u8*, float);
        MoveComponent moveComponent;

        bool __fastcall MoveImplement(u8* car, void*, float amount)
        {
            const bool moved = moveComponent(car, amount);
            // The collision solver separates intersecting bodies later in
            // this simulation step. Acquire support while they still overlap.
            if (moved && CVehicleFeatures::Role(*reinterpret_cast<uint16_t*>(car + addr::EntityModelOffset)) == 530)
                if (const auto& game = Current(); game && game->m_pWorld)
                {
                    auto& world = *game->m_pWorld;
                    world.m_Objects.ProcessForklift(world.m_ScriptEngine, car);
                }
            return moved;
        }

        bool __cdecl ConvertVehicle(u8* buffer, int model, int channel)
        {
            const int role = CVehicleFeatures::Role(model);
            if (model != role && (role == 530 || role == 486))
            {
                // CStreamingInfo::m_CDSize is in 2048-byte sectors. Older
                // published IMGs use the same ASI converter as fresh installs.
                auto info = *reinterpret_cast<const u8* const*>(addr::StreamingInfoArray);
                const auto sectors = info ? *reinterpret_cast<const u32*>(info + 20 * model + 12) : 0;
                try
                {
                    Require(buffer && sectors && sectors <= 16384, "Invalid vehicle stream extent");
                    if (install::ConvertMovingParts({buffer, sectors * 2048}, role))
                        host::LogLine("VEHICLE converted model=%d role=%d moving=6", model, role);
                }
                catch (const std::exception& e)
                {
                    host::LogLine("VEHICLE conversion model=%d: %s", model, e.what());
                    return false;
                }
            }
            return convert(buffer, model, channel);
        }

        // The embedded mesh already includes the PS2 front scale. Both axles
        // read that same scale at render time (SLUS-21590 0x14831C/0x14B504,
        // SLUS-21423 0x13522C/0x1366B8). Suspension uses its own axle sizes.
        __attribute__((naked)) void WheelWidth()
        {
            __asm__("cmpl $0, 0x594(%esi)\njne 1f\n"
                    "cmpl $0x3f800000, 0x458(%esi)\njne 1f\n"
                    "pushl %edx\nmovzwl 0x22(%esi), %edx\n"
                    "cmpw _StoriesVehicleRoles(,%edx,2), %dx\nje 2f\n"
                    "cmpb $0, _StoriesSourceFlags(%edx)\npopl %edx\nje 3f\n"
                    // Skip SA's second width pass. BL identifies a rear wheel.
                    "movl $0x6aa65e, (%esp)\ntestb %bl, %bl\njz 4f\n"
                    "movl $0x3f800000, 0x20(%esp)\n"
                    "testl $0x4000, 0x38c(%esi)\njz 3f\nfmuls _StoriesWideRear\nret\n"
                    "4: testl $0x200, 0x38c(%esi)\njz 3f\nfmuls 0x858cb0\n"
                    "3: ret\n"
                    "2: popl %edx\n"
                    "1: fmuls 0x858cb0\nfdivrs 0x40(%eax)\nret");
        }

        // Preserve the x87 stack, the high word of AX/CX and all other live
        // registers. Each adapter replays the displaced instruction after MOV.
        // Never write a role to CEntity or use it to address a model or COL.
#define READ_ROLE(base, dst) \
    "pushl %edx\n" \
    "movzwl 0x22(%" #base "), %edx\n" \
    "movw _StoriesVehicleRoles(,%edx,2), %" #dst "\n" \
    "popl %edx\n"

        __attribute__((naked)) void CameraControls()
        {
            __asm__(READ_ROLE(edi, ax) "cmpw $443, %ax\nret");
        }
        __attribute__((naked)) void MovingAudio()
        {
            __asm__(READ_ROLE(ecx, ax) "cmpw $443, %ax\nret");
        }
        __attribute__((naked)) void SpecialControl()
        {
            __asm__(READ_ROLE(esi, ax) "cmpw $432, %ax\nret");
        }
        __attribute__((naked)) void WaterCannon()
        {
            __asm__(READ_ROLE(esi, ax) "cmpw $407, %ax\nret");
        }
        __attribute__((naked)) void WaterContact()
        {
            __asm__(READ_ROLE(esi, cx) "cmpw $447, %cx\nret");
        }
        __attribute__((naked)) void StartMovingCollision()
        {
            __asm__(READ_ROLE(edi, cx) "xorl %esi, %esi\nret");
        }
        __attribute__((naked)) void CollisionTransform()
        {
            __asm__(READ_ROLE(edi, ax) "cmpw $486, %ax\nret");
        }
        __attribute__((naked)) void CollisionSpeed()
        {
            __asm__(READ_ROLE(esi, cx) "cmpw $406, %cx\nret");
        }
        __attribute__((naked)) void ComponentPosition()
        {
            __asm__(READ_ROLE(ecx, ax) "cmpw $406, %ax\nret");
        }
        __attribute__((naked)) void ConstructionDamage()
        {
            __asm__(READ_ROLE(esi, ax) "cmpw $406, %ax\nret");
        }
        __attribute__((naked)) void AttachmentRelease()
        {
            __asm__(READ_ROLE(edi, cx) "cmpw $406, %cx\nret");
        }
        __attribute__((naked)) void ObjectSupport()
        {
            __asm__(READ_ROLE(eax, cx) "cmpw $406, %cx\nret");
        }
        __attribute__((naked)) void RenderComponent()
        {
            // Some bodies have no independent turret. Never send a missing
            // CAR_MISC_A to the component animator. Account for the return PC.
            __asm__("pushfl\n"
                    "cmpw $20000, 0x22(%esi)\njb 1f\n"
                    "cmpl $0, 0x698(%esi)\nje 1f\n"
                    READ_ROLE(esi, ax)
                    "jmp 2f\n1: movw 0x22(%esi), %ax\n"
                    "2: popfl\nfstps 0x38(%esp)\nret");
        }
        __attribute__((naked)) void IsLiftEdi()
        {
            __asm__("pushl %eax\n" READ_ROLE(edi, ax) "cmpw $530, %ax\npopl %eax\nret");
        }
        __attribute__((naked)) void IsLiftEsi()
        {
            __asm__("pushl %eax\n" READ_ROLE(esi, ax) "cmpw $530, %ax\npopl %eax\nret");
        }
        __attribute__((naked)) void IsLiftEcx()
        {
            __asm__("pushl %eax\n" READ_ROLE(ecx, ax) "cmpw $530, %ax\npopl %eax\nret");
        }
        __attribute__((naked)) void PoliceIndex()
        {
            __asm__(READ_ROLE(ecx, ax) "movswl %ax, %eax\naddl $-427, %eax\nret");
        }
        __attribute__((naked)) void PoliceOccupants()
        {
            __asm__(READ_ROLE(esi, ax) "movswl %ax, %eax\naddl $-427, %eax\nret");
        }
        // US 1.0 CCarCtrl::CreatePoliceChase has already inserted the
        // pursuer into CWorld when it calls AddPoliceCarOccupants. The next
        // instructions unconditionally use both drivers and the cop's AI.
        extern "C" __attribute__((used)) void __cdecl StoriesDiscardChase(u8* car)
        {
            host::LogLine("TRAFFIC incomplete chase model=%u", *reinterpret_cast<uint16_t*>(car + addr::EntityModelOffset));
            reinterpret_cast<void(__cdecl*)(void*)>(0x563280)(car); // CWorld::Remove
        }
        __attribute__((naked)) void ChaseDrivers()
        {
            // ESI = new police car, EDI = ambient car. Reproduce the original
            // target-driver load. On failure unwind the call and its two
            // pending arguments, then reuse SA's vehicle destructor and exit.
            __asm__("movl 0x460(%edi), %eax\ntestl %eax, %eax\njz 1f\n"
                    "movl 0x460(%esi), %ecx\ntestl %ecx, %ecx\njz 1f\n"
                    "cmpl $0, 0x47c(%ecx)\nje 1f\nret\n"
                    "1: addl $12, %esp\npushl %esi\ncall _StoriesDiscardChase\naddl $4, %esp\n"
                    "movl %esi, %ecx\nmovl $0x42c451, %eax\njmp *%eax\n");
        }
        __attribute__((naked)) void OccupantType()
        {
            // A Stories patrol bike uses the city's streamed officer. SA's
            // bike-specific branch otherwise constructs the stock LAPDM1.
            __asm__("movzwl 0x22(%edi), %eax\ncmpl $523, %eax\nje 1f\n"
                    "movzwl _StoriesVehicleRoles(,%eax,2), %eax\n"
                    "cmpl $523, %eax\njne 1f\nmovl $596, %eax\n"
                    "1: movswl %ax, %eax\naddl $-407, %eax\nret");
        }
        __attribute__((naked)) void SirenIndex()
        {
            __asm__(READ_ROLE(ecx, ax) "movswl %ax, %eax\naddl $-407, %eax\nret");
        }
        __attribute__((naked)) void TankControl()
        {
            __asm__(READ_ROLE(esi, ax) "cmpw $564, %ax\nret");
        }
        __attribute__((naked)) void PlaneWeapon()
        {
            __asm__(READ_ROLE(ecx, ax) "movswl %ax, %eax\naddl $-425, %eax\nret");
        }
        __attribute__((naked)) void FirePlaneWeapon()
        {
            __asm__(READ_ROLE(esi, ax) "movswl %ax, %eax\nsubl $425, %eax\nret");
        }
        // The model-specific muzzle is read first using the real model
        // index. Only SA's fallback offset switch needs the role.
        __attribute__((naked)) void GunOffset()
        {
            __asm__("movzwl %cx, %eax\nmovswl _StoriesVehicleRoles(,%eax,2), %eax\n"
                    "leal -425(%eax), %eax\nret");
        }
        __attribute__((naked)) void OrdnanceOffset()
        {
            __asm__("movzwl %di, %eax\nmovswl _StoriesVehicleRoles(,%eax,2), %eax\n"
                    "leal -425(%eax), %eax\nret");
        }
#undef READ_ROLE

        // SA reads model 530 directly for the fork's original pivot. Use
        // the actual clump from the relocated model table, even on stock SA.
        extern "C" __attribute__((used)) u8* __cdecl StoriesForkModel(const u8* car)
        {
            return host::ModelInfo(*reinterpret_cast<const uint16_t*>(car + addr::EntityModelOffset));
        }
        __attribute__((naked)) void ForkModel()
        {
            __asm__("pushl %ecx\npushl %edx\npushl %esi\ncall _StoriesForkModel\n"
                    "addl $4, %esp\npopl %edx\npopl %ecx\nret");
        }

        template <size_t N> void Dispatch(uintptr_t site, const char (&original)[N], void (*lookup)())
        {
            if (!host::Matches(site, original))
            {
                host::LogLine("VEHICLE incompatible dispatch %08x", unsigned(site));
                host::Stop("Unsupported SA vehicle dispatch");
            }
            host::ReplaceWithCall(site, uintptr_t(lookup), N - 1);
        }
    } // namespace

    int CVehicleFeatures::Role(int model)
    {
        return unsigned(model) < std::size(StoriesVehicleRoles) ? StoriesVehicleRoles[model] : model;
    }

    bool CVehicleFeatures::ForkSupport(u8* car, float& heel, float& toe, float& halfWidth, float& blade)
    {
        // Read the source COL, not the special per-frame copy. The latter may
        // already include this frame's translation when SCM runs.
        const auto model = *reinterpret_cast<const uint16_t*>(car + addr::EntityModelOffset);
        const auto info = host::ModelInfo(model);
        const auto col = info ? *reinterpret_cast<const u8* const*>(info + 0x14) : nullptr;
        const auto data = col ? *reinterpret_cast<const u8* const*>(col + 0x2c) : nullptr;
        if (!data)
            return false;
        struct tSphere
        {
            float x, y, z, radius;
            u8 material, piece, lighting, light;
        };
        static_assert(sizeof(tSphere) == 0x14);
        const auto spheres = *reinterpret_cast<const tSphere* const*>(data + 8);
        const auto count = *reinterpret_cast<const uint16_t*>(data);
        heel = std::numeric_limits<float>::max();
        toe = halfWidth = 0.f;
        blade = -heel;
        for (unsigned i = 0; spheres && i < count; ++i)
        {
            const auto& s = spheres[i];
            if (s.material != 65)
                continue;
            heel = std::min(heel, s.y - s.radius);
            toe = std::max(toe, s.y + s.radius);
            halfWidth = std::max(halfWidth, std::abs(s.x) + s.radius);
            blade = std::max(blade, s.z - s.radius);
        }
        if (toe > heel)
            return true;
        // Original SA implements its two rails with moving COL3 triangles.
        if (model != 530)
            return false;
        heel = 145.f / 128;
        toe = 257.f / 128;
        halfWidth = 51.f / 128;
        blade = -56.f / 128;
        return true;
    }

    void CVehicleFeatures::SetSourceFlags(uint16_t model, bool enabled)
    {
        StoriesSourceFlags[model] = enabled;
    }

    void CVehicleFeatures::Bind(const CModelBindings* bindings)
    {
        std::ranges::fill(StoriesSourceFlags, false);
        for (unsigned i = 0; i < std::size(StoriesVehicleRoles); ++i)
            StoriesVehicleRoles[i] = uint16_t(i);
        lcsInitialLocks.clear();
        lcsInjection = -1;
        if (!bindings)
            return;
        const auto* resources = CGameResources::Current();
        const bool lcs = resources && resources->m_Manifest.m_Story == eStory::LCS;
        for (const auto& [source, binding] : bindings->m_VehicleSlots)
        {
            StoriesVehicleRoles[binding.first] = uint16_t(bindings->VehicleRole(binding.first));
            if (lcs)
            {
                lcsInitialLocks.emplace(binding.first, StartsLocked(source));
                if (source == 155) // SLUS-21423 0x12EB50 compares model 0x9B.
                    lcsInjection = binding.first;
            }
        }
        host::LogLine("VEHICLE roles=%u", unsigned(bindings->m_VehicleSlots.size()));
    }

    void CVehicleFeatures::Install()
    {
        static_assert(addr::EntityModelOffset == 0x22);
        Bind(nullptr);
        auto wheelCall = [](uintptr_t site, uintptr_t original, void (*adapter)())
        {
            if (!host::DirectsTo(site, original))
            {
                host::LogLine("TYRE unexpected call site=%x target=%x expected=%x", site,
                              site + 5 + *reinterpret_cast<const u32*>(site + 1), original);
                host::Stop("Unsupported SA wheel contact");
            }
            host::Branch(site, uintptr_t(adapter), 0xe8);
        };
        static_assert(addr::VehicleHandling == 0x384 && addr::HandlingDriveType == 0x74);
        StoriesOriginalFront = host::OriginalCall(0x6A4EEF, HasFrontDrive);
        StoriesOriginalRear = host::OriginalCall(0x6A4F1D, HasRearDrive);
        StoriesOriginalHeat = host::OriginalCall(0x6A50A4, HasRearDrive);
        host::Branch(0x6A4EEF, uintptr_t(&CarFrontDrive), 0xe8);
        host::Branch(0x6A4F1D, uintptr_t(&CarRearDrive), 0xe8);
        host::Branch(0x6A50A4, uintptr_t(&CarRearHeat), 0xe8);
        for (auto site : {0x6A54AA, 0x6A5934})
            wheelCall(site, GetAdhesiveLimit, CarAdhesion);
        for (auto site : {0x6A54EC, 0x6A5976})
            wheelCall(site, GetWetMultiplier, CarWetGrip);
        for (auto site : {0x6B296B, 0x6BAAEF, 0x6BADAE, 0x6BB324, 0x6BB6CA})
            wheelCall(site, GetAdhesiveLimit, ControlAdhesion);
        for (auto site : {0x6BAE12, 0x6BB38E, 0x6BB72E})
            wheelCall(site, GetWetMultiplier, BikeWetGrip);
        damageParticles = reinterpret_cast<DamageParticles>(host::OriginalCall(DamageParticleCall, 0x6D2A80));
        host::Branch(DamageParticleCall, uintptr_t(&AddDamageParticles), 0xe8);
        moveComponent = reinterpret_cast<MoveComponent>(host::OriginalCall(0x6B2016, UpdateMovingCollision));
        host::Branch(0x6B2016, uintptr_t(&MoveImplement), 0xe8);
        convert = reinterpret_cast<Convert>(host::OriginalCall(0x40E2C5, 0x40C6B0));
        host::Branch(0x40E2C5, uintptr_t(&ConvertVehicle), 0xe8);
        static_assert(addr::VehicleHandlingFlags == 0x38C && addr::VehicleSubType == 0x594);
        if (!host::Matches(0x6AA65E, "\x8b\x44\x24\x1c\xd8\x4c\x24\x1c"))
            host::Stop("Unsupported SA wheel scale");
        Dispatch(0x6AA4F2, "\xd8\x0d\xb0\x8c\x85\x00\xd8\x78\x40", WheelWidth);
        Dispatch(0x6AE859, "\x66\x8b\x46\x22\x66\x3d\x34\x02", TankControl);
        for (auto site : {0x6D3E00, 0x6D3F30, 0x6D4125, 0x6D45D5, 0x6D4900})
            Dispatch(site, "\x0f\xbf\x41\x22\x05\x57\xfe\xff\xff", PlaneWeapon);
        for (auto site : {0x6D4D5E, 0x6E3457})
            Dispatch(site, "\x0f\xbf\x46\x22\x05\x57\xfe\xff\xff", FirePlaneWeapon);
        Dispatch(0x6D514F, "\x0f\xbf\x46\x22\x2d\xa9\x01\x00\x00", FirePlaneWeapon);
        Dispatch(0x6D42FE, "\x8d\x81\x57\xfe\xff\xff", GunOffset);
        Dispatch(0x6D474B, "\x8d\x87\x57\xfe\xff\xff", OrdnanceOffset);
        // SA 1.0 US CAutomobile only asks this question when the lock is still 1.
        Require(host::DirectsTo(0x6B11C2, PoliceCheck) &&
                    host::Matches(0x6B11C7, "\x84\xC0\x74\x0A\xC7\x86\xF8\x04\x00\x00\x05\x00\x00\x00"),
                "Unsupported SA initial door lock");
        host::Branch(0x6B11C2, uintptr_t(&InitialPoliceLock), 0xe8);
        Dispatch(PoliceCheck, "\x0f\xbf\x41\x22\x05\x55\xfe\xff\xff", PoliceIndex);
        Dispatch(0x41C0A6, "\x0f\xbf\x46\x22\x05\x55\xfe\xff\xff", PoliceOccupants);
        static_assert(addr::VehicleDriver == 0x460 && addr::PedIntelligence == 0x47C);
        Require(host::DirectsTo(0x42C620, addr::AddPoliceCarOccupants) &&
                    host::Matches(0x42C451, "\x8B\x06\x6A\x01\xFF\x10\x32\xC0") &&
                    host::Matches(0x42C644, "\x83\xC4\x08"),
                "Unsupported SA police chase setup");
        Dispatch(0x42C625, "\x8B\x87\x60\x04\x00\x00", ChaseDrivers);
        Dispatch(0x613A68, "\x0f\xbf\x47\x22\x05\x69\xfe\xff\xff", OccupantType);
        Dispatch(SirenCheck, "\x0f\xbf\x41\x22\x05\x69\xfe\xff\xff", SirenIndex);
        Dispatch(0x525462, "\x66\x8b\x47\x22\x66\x3d\xbb\x01", CameraControls);
        Dispatch(0x4FB26B, "\x66\x8b\x41\x22\x66\x3d\xbb\x01", MovingAudio);
        Dispatch(0x6B1E26, "\x66\x8b\x4e\x22\x66\x81\xf9\xbf\x01", WaterContact);
        Dispatch(0x6B1F4B, "\x66\x8b\x46\x22\x66\x3d\x97\x01", WaterCannon);
        Dispatch(0x6B1F77, "\x66\x8b\x46\x22\x66\x3d\xb0\x01", SpecialControl);
        Dispatch(0x6A1480, "\x66\x8b\x4f\x22\x33\xf6", StartMovingCollision);
        Dispatch(0x6A173B, "\x66\x8b\x47\x22\x66\x3d\xe6\x01", CollisionTransform);
        Dispatch(0x6A1F69, "\x66\x8b\x4e\x22\x66\x81\xf9\x96\x01", CollisionSpeed);
        Dispatch(0x6A2162, "\x66\x8b\x41\x22\x66\x3d\x96\x01", ComponentPosition);
        Dispatch(0x6AC297, "\x66\x8b\x46\x22\xd9\x5c\x24\x34", RenderComponent);
        Require(host::Matches(0x6AC730, "\xa1") && host::Matches(0x6AC735, "\x8b\x40\x1c"),
                "Unsupported SA fork frame lookup");
        host::Branch(0x6AC730, uintptr_t(&ForkModel), 0xe8);
        Dispatch(0x54742F, "\x66\x8b\x4f\x22\x66\x81\xf9\x96\x01", AttachmentRelease);
        Dispatch(0x5A21C9, "\x66\x8b\x48\x22\x66\x81\xf9\x96\x01", ObjectSupport);
        for (auto site : {0x5A0052, 0x6D67B7})
            Dispatch(site, "\x66\x8b\x46\x22\x66\x3d\x96\x01", ConstructionDamage);
        for (auto site : {0x54D70D, 0x5A0EBF, 0x6A1648, 0x6E0FF8})
            Dispatch(site, "\x66\x81\x7f\x22\x12\x02", IsLiftEdi);
        Dispatch(0x5470BF, "\x66\x81\x79\x22\x12\x02", IsLiftEcx);
        Dispatch(0x6AD378, "\x66\x81\x7e\x22\x12\x02", IsLiftEsi);
    }
} // namespace stories::sa
