#include "Core/Game.h"
#include "Game/VCS/ScriptCommands.h"
#include "Platform/SA/PedDamage.h"
#include "Platform/SA/Pickup.h"
#include <cctype>
#include "Frontend/Frontend.h"
#include "Animation/AnimBlendAssociation.h"
namespace stories
{
    using enum stories::vcs::eScriptCommands;
    namespace
    {
        // Read SA's script sphere and C3dMarker pools independently of the VM.
        struct tScriptSphere
        {
            u8 used, pad;
            uint16_t serial;
            u32 id;
            CVector pos;
            float radius;
        };
        struct tMarker
        {
            u8 matrix[0x30];
            CVector pos;
            u8 tail[0x48 - 0x3c];
            void* atomic;
            void* material;
            uint16_t type;
            u8 used, active;
            u32 id;
            u8 r, g, b, a;
            u8 pulse[12];
            float size;
            u8 rest[0xa0 - 0x6c];
        };
        static_assert(sizeof(tScriptSphere) == 0x18 && sizeof(tMarker) == 0xa0);
        // Driver assistance only. Feed SA a stream from the fire engine's
        // nozzle. Water, collisions, fire strength and script state remain
        // owned by SA and the original mission.
        void AimWaterCannon(CWorld& world, int car, uint64_t now, uint64_t& reportAt, std::ostream& out)
        {
            auto vehicle = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(car);
            constexpr int fireEngine = 407;
            if (!vehicle || *reinterpret_cast<uint16_t*>(vehicle + 0x22) != fireEngine)
                return;
            struct tFire
            {
                u8 flags, padding;
                int16_t reference;
                CVector position;
                u8 data[24];
            };
            static_assert(sizeof(tFire) == 0x28);
            const auto& fires = *reinterpret_cast<const tFire(*)[60]>(sa::addr::FireManager);
            auto nozzle = reinterpret_cast<void**>(vehicle + sa::addr::AutomobileNodes)[sa::addr::CarMiscA];
            CVector source;
            if (nozzle)
            {
                auto matrix = reinterpret_cast<u8*(__cdecl*)(void*)>(sa::addr::RwFrameGetLTM)(nozzle);
                source = *reinterpret_cast<CVector*>(matrix + 0x30);
            }
            else
            {
                auto& engine = world.m_ScriptEngine;
                engine.ExecuteCommand(sa::COMMAND_GET_OFFSET_FROM_CAR_IN_WORLD_COORDS, car, 0.f, 1.5f, 1.8f,
                                      sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
                source = {engine.GetFloatResult(0), engine.GetFloatResult(1), engine.GetFloatResult(2)};
            }
            const tFire* target = nullptr;
            float nearest = 40.f;
            int count = 0;
            for (const auto& fire : fires)
            {
                if ((fire.flags & 3) != 3)
                    continue;
                ++count;
                const auto distance = (fire.position - source).GetLength();
                if (distance < nearest && distance > .1f)
                {
                    target = &fire;
                    nearest = distance;
                }
            }
            if (now >= reportAt)
            {
                out << "TEST hose fires=" << count << " nozzle=" << source.x << "," << source.y << "," << source.z;
                if (target)
                    out << " target=" << target->position.x << "," << target->position.y << "," << target->position.z;
                out << "\n" << std::flush;
                reportAt = now + 1000;
            }
            if (!target)
                return;
            const auto delta = target->position - source;
            const float horizontal = std::hypot(delta.x, delta.y);
            if (horizontal < .1f)
                return;
            // CWaterCannon applies 1/250 gravity per SA timestep.
            const float lift = .008f * horizontal * horizontal;
            const float angle = std::clamp(std::atan2(delta.z + lift, horizontal), -.349066f, .349066f);
            const float scale = std::cos(angle) / horizontal;
            const CVector direction{delta.x * scale, delta.y * scale, std::sin(angle)};
            if (nozzle)
                source = source + direction * 1.2f;
            const auto speed = *reinterpret_cast<const CVector*>(vehicle + sa::addr::MoveSpeedOffset);
            CVector stream = direction * .5f + CVector{speed.x, speed.y, speed.z * .3f};
            reinterpret_cast<void(__cdecl*)(uintptr_t, CVector*, CVector*)>(sa::addr::UpdateWaterCannon)(
                reinterpret_cast<uintptr_t>(vehicle), &source, &stream);
        }

        // Follow CTaskSimplePlayerOnFoot's attack command path. Pad pulses
        // issued on the script tick can miss the player's input poll.
        void SwingWeapon(int actor, int opponent)
        {
            using namespace sa::addr;
            auto get = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed);
            auto player = get(actor);
            auto target = get(opponent);
            if (!player || !target)
                return;
            auto intel = *reinterpret_cast<u8**>(player + PedIntelligence);
            if (!intel)
                return;
            auto manager = intel + IntelligenceTaskManager;
            constexpr int attack = 0, strike = 11;
            if (reinterpret_cast<void*(__thiscall*)(void*, int)>(GetSecondaryTask)(manager, attack))
            {
                if (auto task = reinterpret_cast<void*(__thiscall*)(void*)>(GetTaskFighting)(intel))
                    reinterpret_cast<bool(__thiscall*)(void*, void*, u8)>(ControlFight)(task, target, strike);
                return;
            }
            if (auto task = reinterpret_cast<void*(__cdecl*)(unsigned)>(AllocateTask)(FightTaskSize))
            {
                reinterpret_cast<void(__thiscall*)(void*, void*, int, unsigned)>(ConstructFight)(
                    task, target, strike, 2000);
                reinterpret_cast<void(__thiscall*)(void*, void*, int)>(SetSecondaryTask)(manager, task, attack);
            }
        }

        struct tWeapon
        {
            u32 type, state, clip, total, next;
            u8 extra[8];
        };
        static_assert(sizeof(tWeapon) == 0x1C);

        // SA's player drive-by task can aim without pulling the trigger.
        // The lab supplies the shot through the equipped gun. SA retains
        // ownership of ammo, cooldown, line of sight, hits and damage.
        void FireTestWeapon(int actor, int target, CVector origin, CVector at, CVector direction, bool passenger)
        {
            auto get = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed);
            auto ped = get(actor);
            auto enemy = get(target);
            if (!ped || !enemy)
                return;
            const int slot = ped[sa::addr::PedActiveWeaponSlot];
            if (slot != 4 && (passenger || (slot != 5 && slot != 3)))
                return;
            auto gun = reinterpret_cast<tWeapon*>(ped + sa::addr::PedWeapons) + ped[sa::addr::PedActiveWeaponSlot];
            const auto clock = *reinterpret_cast<u32*>(sa::addr::TimeInMilliseconds);
            if ((gun->type < (passenger ? 28 : 25) || gun->type > 32) || !gun->total ||
                gun->state > 1 || (gun->next && int(clock - gun->next) < 0))
                return;
            using Fire = bool(__thiscall*)(tWeapon*, void*, CVector*, CVector*, void*, CVector*, CVector*);
            CVector start = origin + direction * (passenger ? .55f : .15f) + CVector{0.f, 0.f, passenger ? .55f : .24f};
            CVector barrel = start + direction * .6f;
            // SA 1.0 US 0x73FDDF. Passing a target to a standing player's
            // CWeapon::Fire bypasses the normal forward trace. Supply the
            // heading above and leave both target arguments empty on foot.
            at.z += .35f;
            reinterpret_cast<Fire>(sa::addr::WeaponFire)(gun, ped, &start, &barrel, passenger ? enemy : nullptr,
                                                        passenger ? &at : nullptr, nullptr);
        }

        // SA classifies quads separately from bikes even though the rider is exposed.
        bool IsExposedRider(CWorld& world, int ped)
        {
            auto& engine = world.m_ScriptEngine;
            if (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_ON_ANY_BIKE, ped))
                return true;
            engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, ped, sa::tScriptOutput{0});
            const auto car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(engine.GetResult());
            constexpr int quad = 2;
            return car && *reinterpret_cast<const int*>(car + sa::addr::VehicleType) == quad;
        }

        // Never assume the target's height is safe on the other side of
        // a wall or over a drop. Check the loaded SA world before relocating.
        bool FindFiringPosition(CVector target, CVector offset, CVector& point, bool level, bool seated)
        {
            auto ground = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
                sa::addr::FindGroundZFor3DCoord);
            auto clear = reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, bool, bool, bool, bool,
                                                         bool, bool, bool)>(sa::addr::GetIsLineOfSightClear);
            // Small rooms and counters can occlude all four cardinal points.
            // Search progressively tighter rings while keeping the floor and LOS tests.
            const float radius = std::hypot(offset.x, offset.y);
            const float angle = std::atan2(offset.y, offset.x);
            for (int i = 0; i < 24; ++i)
            {
                const float yaw = angle + .7853981634f * float(i % 8);
                const float range = std::max(1.15f, radius * (1.f - .3f * float(i / 8)));
                point = target + CVector{range * std::cos(yaw), range * std::sin(yaw), 0.f};
                bool hit = false;
                const float floor = ground(point.x, point.y, target.z + 1.f, &hit, nullptr);
                // A guard on a loading bay or vehicle bed can stand above the adjacent road.
                if (!hit || !std::isfinite(floor) || floor > target.z || target.z - floor > 3.5f)
                    continue;
                point.z = floor + 1.05f;
                if (level && std::abs(point.z - target.z) > .35f)
                    continue;
                const auto muzzle = point + CVector{0.f, 0.f, .55f};
                const auto torso = target + CVector{0.f, 0.f, .18f};
                if (clear(muzzle, torso, true, true, false, true, true, false, false) &&
                    clear(point, target, true, !seated, false, true, true, false, false))
                    return true;
            }
            return false;
        }

        // SA's car generators can create parked cars outside the set of
        // handles known to script threads. Use the live pool generation.
        int FindEscortVehicle(CWorld& world, CVector origin, int required)
        {
            const auto pool = *reinterpret_cast<u8**>(sa::addr::VehiclePool);
            if (!pool)
                return -1;
            auto& engine = world.m_ScriptEngine;
            const auto flags = *reinterpret_cast<const u8**>(pool + 4);
            const auto capacity = *reinterpret_cast<u32*>(pool + 8);
            float best = 220.f;
            bool preferCar = false;
            int selected = -1;
            for (u32 i = 0; i < capacity; ++i)
            {
                if (flags[i] & 0x80)
                    continue;
                const int car = int(i << 8) | flags[i];
                if (!engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, car) ||
                    engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, car) ||
                    engine.ExecuteCommand(sa::COMMAND_IS_CAR_IN_WATER, car))
                    continue;
                const auto distance = (world.GetPosition(car, true) - origin).GetLength();
                auto vehicle = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(car);
                if (!vehicle || distance >= 220.f)
                    continue;
                const bool automobile = *reinterpret_cast<const int*>(vehicle + sa::addr::VehicleType) == 0;
                if ((!automobile && preferCar) || (automobile == preferCar && distance >= best))
                    continue;
                engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, car, sa::tScriptOutput{0});
                if (engine.GetResult() > 0)
                    continue;
                engine.ExecuteCommand(sa::COMMAND_GET_MAXIMUM_NUMBER_OF_PASSENGERS, car, sa::tScriptOutput{0});
                if (engine.GetResult() < required)
                    continue;
                best = distance;
                preferCar = automobile;
                selected = car;
            }
            return selected;
        }

        // Sample the native pools on host frames, including frames between VM ticks.
        void TraceHudFrame(std::ostream& out, int phase)
        {
            static const bool enabled = GetEnvironmentVariableA("STORIES_HUD_TRACE", nullptr, 0) != 0;
            if (!enabled)
                return;
            const auto text = *reinterpret_cast<const char* const*>(sa::addr::BriefMessages);
            const auto big = reinterpret_cast<const char*>(sa::addr::BigMessages);
            static unsigned count = 0, sequence = 0;
            if (*big)
            {
                if (++count == 1)
                    ++sequence;
                if (count == 12 || count == 55 || count == 100)
                    VcsSnapshot(674000 + sequence * 100 + count);
            }
            else
                count = 0;
            out << "HUD_FRAME ms=" << *reinterpret_cast<const u32*>(sa::addr::TimeInMilliseconds)
                << " phase=" << phase;
            for (auto& m : *reinterpret_cast<const tMarker(*)[32]>(sa::addr::MarkerArray))
                if (m.atomic && m.active && (m.type == 1 || m.type == 5))
                    out << " marker=" << m.id << "," << m.type << "," << m.size << "," << int(m.r) << ","
                        << int(m.g) << "," << int(m.b);
            if (*big)
                out << " big=" << std::string_view(big, strnlen(big, 128));
            out << " brief=" << (text ? text : "") << '\n';
        }

        void TraceMarkers(std::ostream& out, int phase, int handle)
        {
            out << "OBJECTIVE phase=" << phase << " handle=" << handle << "\n";
            for (auto& s : *reinterpret_cast<const tScriptSphere(*)[16]>(sa::addr::ScriptSphereArray))
                if (s.used)
                    out << "NATIVE_SPHERE id=" << s.id << " serial=" << s.serial << " pos=" << s.pos.x << ","
                        << s.pos.y << "," << s.pos.z << " radius=" << s.radius << "\n";
            for (auto& m : *reinterpret_cast<const tMarker(*)[32]>(sa::addr::MarkerArray))
                if (m.atomic)
                    out << "NATIVE_MARKER id=" << m.id << " type=" << m.type << " pos=" << m.pos.x << ","
                        << m.pos.y << "," << m.pos.z << " size=" << m.size << " rgba=" << int(m.r) << ","
                        << int(m.g) << "," << int(m.b) << "," << int(m.a) << " used=" << int(m.used)
                        << " active=" << int(m.active) << "\n";
            out << std::flush;
        }
    } // namespace

    void CGame::AuditMission(const scm::CRunningScript& t, const scm::tScriptCommand& d, scm::eOpcodeStatus status)
    {
        static const bool storyTest = CFileMgr::HasArgument(" -stories-story-test");
        const bool campaign = CFileMgr::HasArgument(" -stories-campaign-test");
        if (storyTest && status == scm::eOpcodeStatus::Host)
        {
            if (m_bObserveShots &&
                (d.op == COMMAND_RESTORE_CAMERA || d.op == COMMAND_RESTORE_CAMERA_JUMPCUT ||
                 d.op == COMMAND_POINT_CAMERA_AT_CAR || d.op == COMMAND_POINT_CAMERA_AT_PLAYER ||
                 d.op == COMMAND_POINT_CAMERA_AT_CHAR))
            {
                m_nShotCaptureAt = 0;
                m_nShotEntity = -1;
                m_Output << "TEST shot end " << Describe(t, d) << "\n";
                if (d.args.size() == 3 && d.args[1].AsInt() == 15 && d.args[2].AsInt() == 2)
                {
                    m_nShotEntity = d.args[0].AsInt();
                    m_bShotVehicle = d.op == COMMAND_POINT_CAMERA_AT_CAR;
                    const auto eye = m_pWorld->m_Camera.m_Eye;
                    m_Output << "TEST fixed entity ms=" << m_pScripts->m_VM.m_nClock << " eye=" << eye.x << ","
                             << eye.y << "," << eye.z << " target=" << d.args[0].AsInt() << "\n";
                }
            }
            if (m_bObserveShots && d.op == COMMAND_POINT_CAMERA_AT_POINT)
            {
                m_nShotEntity = -1;
                m_nShotCaptureAt = m_pScripts->m_VM.m_nClock + 2700;
            }
            if (m_bObserveShots && d.op == COMMAND_UNKNOWN_CHAR_ANIMATION_6727)
            {
                const auto& mgr = m_pWorld->m_CutsceneMgr;
                const auto* pose = mgr.m_Animations.Find(d.args[1].AsInt(), d.args[2].AsInt());
                if (pose && pose->clip != mgr.m_JawClip)
                    m_TestGestures[d.args[0].AsInt()] = pose->clip;
            }
            if (campaign && d.op == COMMAND_ADD_SPRITE_BLIP_FOR_CONTACT_POINT && d.args.size() == 5 &&
                d.args[4].ptr && (d.args[3].AsInt() == 43 || d.args[3].AsInt() == 40))
            {
                m_TestContacts[d.args[4].ptr->AsInt()] = {d.args[0].AsFloat(), d.args[1].AsFloat(), d.args[2].AsFloat()};
                m_nNextContact = m_pScripts->m_VM.m_nClock + 5000;
                m_Output << "TEST contact " << Describe(t, d) << "\n" << std::flush;
            }
            if (campaign && d.op == COMMAND_REMOVE_BLIP)
                m_TestContacts.erase(d.args[0].AsInt());
            if (((d.op == COMMAND_ADD_SPRITE_BLIP_FOR_CONTACT_POINT && !m_Resumed && !m_pScripts->GetMissionRequests(44)) ||
                 (m_bTestMarkers && d.op == COMMAND_ADD_BLIP_FOR_COORD &&
                  (t.m_nMissionId == 44 || (campaign && t.m_bMissionScoped)))) && d.args.size() >= 4)
            {
                m_Contact = CVector{d.args[0].AsFloat(), d.args[1].AsFloat(), d.args[2].AsFloat()};
                if (!m_TestCheckpoint)
                    m_nNextTravel = m_pScripts->m_VM.m_nClock + 2300;
            }
            // Only drive to the active checkpoint. Races create another blip for the following turn.
            if (campaign && m_bTestMarkers && t.m_bMissionScoped && d.op == COMMAND_DRAW_CHECKPOINT)
            {
                const CVector point{d.args[0].AsFloat(), d.args[1].AsFloat(), d.args[2].AsFloat()};
                if (!m_TestCheckpoint || (point - *m_TestCheckpoint).GetLength() > .1f)
                    m_nNextTravel = m_pScripts->m_VM.m_nClock + 450;
                m_TestCheckpoint = point;
                m_Contact = point;
            }
            if (campaign && m_bTestMarkers && t.m_bMissionScoped && d.op == COMMAND_DIM_BLIP && m_TestCheckpoint)
                m_Contact = m_TestCheckpoint;
            if (d.op == COMMAND_MISSION_HAS_FINISHED)
            {
                m_TestCheckpoint.reset();
                m_nTestOpponent = -1;
            }
            if (d.op == COMMAND_CREATE_PICKUP_WITH_AMMO && d.args.size() == 7 && d.args.back().ptr &&
                d.args[1].AsInt() == 11 && CWeapon::ToScript(22, m_pWorld->m_ModelInfo.GetModelId(d.args[0].AsInt())) >= 0)
                m_TestAmmoPickups.emplace(d.args.back().ptr->AsInt(),
                                          CVector{d.args[3].AsFloat(), d.args[4].AsFloat(), d.args[5].AsFloat()});
            if (d.op == COMMAND_ADD_BLIP_FOR_CHAR && t.m_bMissionScoped && d.args.size() == 2 && d.args[1].ptr)
            {
                m_TestTargets[d.args[1].ptr->AsInt()] = d.args[0].AsInt();
                m_Captures.insert(44003);
            }
            if (d.op == COMMAND_CHANGE_BLIP_DISPLAY && t.m_bMissionScoped)
            {
                const int id = d.args[0].AsInt();
                if (d.args[1].AsInt() == 0 && m_pWorld->m_Markers.HasBlip(id))
                    m_HiddenTestBlips.insert(id);
                else
                    m_HiddenTestBlips.erase(id);
            }
            if (d.op == COMMAND_REMOVE_BLIP)
            {
                m_HiddenTestBlips.erase(d.args[0].AsInt());
                m_TestTargets.erase(d.args[0].AsInt());
                m_TestFriends.erase(d.args[0].AsInt());
            }
            if (d.op == COMMAND_CHANGE_BLIP_COLOUR)
            {
                const int handle = d.args[0].AsInt(), colour = d.args[1].AsInt();
                if (campaign && colour == 2 && m_TestTargets.contains(handle))
                {
                    m_TestFriends[handle] = m_TestTargets.at(handle);
                    m_nNextTravel = m_pScripts->m_VM.m_nClock + 1800;
                }
                if (colour == 0 && m_TestFriends.contains(handle))
                    m_TestTargets[handle] = m_TestFriends.at(handle);
                if (colour != 2)
                    m_TestFriends.erase(handle);
                if (colour != 0)
                    m_TestTargets.erase(handle);
            }
            if (!m_bObserveShots && d.op == COMMAND_GET_PAD_STATE && d.args[0].AsInt() == 44 && t.m_bMissionScoped &&
                m_pWorld->m_bHudHidden && !m_pWorld->m_bHandedOff && !m_pWorld->m_CutsceneMgr.m_bPlaying &&
                m_pScripts->m_VM.m_nClock >= m_nNextSkip)
            {
                m_pWorld->SkipCutscene();
                m_nNextSkip = m_pScripts->m_VM.m_nClock + 1600;
            }
            if (d.op == COMMAND_ADD_BLIP_FOR_CAR && t.m_nMissionId == 44 && !d.args.empty())
            {
                m_nTestVehicle = d.args[0].AsInt();
                m_bEnterTestVehicle = true;
                // Let the passenger's native entry task finish before test travel.
                m_nNextTravel = m_pScripts->m_VM.m_nClock + 6500;
            }
        }
        if (!t.m_bMissionScoped || status == scm::eOpcodeStatus::VM || status == scm::eOpcodeStatus::Host ||
            !m_UnboundSites.insert(d.pc).second)
            return;
        m_Missing << m_pScripts->m_VM.m_nClock << '\t' << m_pScripts->m_VM.m_aScriptSpace[5368].AsInt() << '\t'
                  << int(status) << '\t' << Describe(t, d) << '\n'
                  << std::flush;
    }

    void CGame::ApplyCampaignPad()
    {
        if (m_bStopped || !m_pScripts || !m_pWorld ||
            (!m_bTestLiberty && (!m_bTestMission || !CFileMgr::HasArgument(" -stories-campaign-test"))))
            return;
        if (*reinterpret_cast<bool*>(sa::addr::MenuActive) || m_pWorld->m_CutsceneMgr.m_bPlaying)
        {
            m_TestButtonsUntil.fill(0);
            return;
        }
        const uint64_t now = m_pScripts->m_VM.m_nClock;
        auto pad = reinterpret_cast<short*>(sa::addr::PadState);
        for (size_t i = 4; i < m_TestButtonsUntil.size(); ++i)
            if (now < m_TestButtonsUntil[i])
                pad[i] = 255;
    }

    // Only available in the scripted campaign lab. This accepts player actions,
    // never SCM addresses, variable writes, objective or progression commands.
    void CGame::CampaignInput(uint64_t now)
    {
        // Keep autonomous probes on their normal cadence, but accept pad
        // input on the next frame. A half-second poll misses timing windows.
        const auto file = fs::path(CFileMgr::Build) / "campaign.in";
        if (now < m_nNextProbe && GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES)
            return;
        m_nNextProbe = now + 500;
        auto& b = *m_pWorld;
        auto& engine = b.m_ScriptEngine;
        std::ifstream input(file);
        std::string action;
        const bool manual = bool(input >> action);
        const auto player = b.m_Player.m_nActor;
        if (manual && action == "frame")
        {
            // A single replaceable frame keeps the campaign probe bounded.
            VcsSnapshot(672000);
            input.close();
            std::error_code ec;
            fs::remove(file, ec);
            return;
        }
        if (manual && action == "shots")
        {
            std::string mode;
            if (input >> mode && (mode == "on" || mode == "off" || mode == "script"))
            {
                m_bObserveShots = mode != "off";
                m_bSkipMotionCapture = mode == "script";
            }
            m_TestGestures.clear();
            m_nShotCaptureAt = 0;
            m_Output << "TEST observe shots=" << m_bObserveShots << "\n" << std::flush;
            input.close();
            std::error_code ec;
            fs::remove(file, ec);
            return;
        }
        if (m_bObserveShots && b.m_bHudHidden && b.IsPedValid(player))
        {
            const auto eye = CCoronas::CameraPosition();
            const auto pos = b.GetPosition(player);
            auto point = [&](CVector v) { m_Output << v.x << "," << v.y << "," << v.z; };
            m_Output << "TEST shot ms=" << now << " camera=";
            point(eye);
            m_Output << " requested=";
            point(m_nShotEntity >= 0 ? b.m_Camera.m_Eye : b.m_Camera.m_Current.eye);
            m_Output << " aim=";
            if (m_nShotEntity < 0)
                point(b.m_Camera.m_Current.aim);
            else if (m_bShotVehicle ? b.IsVehicleValid(m_nShotEntity) : b.IsPedValid(m_nShotEntity))
                point(b.GetPosition(m_nShotEntity, m_bShotVehicle));
            else
                m_Output << "unavailable";
            m_Output << " pan=" << b.m_Camera.m_nDuration;
            const auto index = *reinterpret_cast<const u8*>(sa::addr::ActiveCam);
            if (index < 3)
                m_Output << " mode=" << *reinterpret_cast<const uint16_t*>(sa::addr::CameraMode + index * sa::addr::CamSize)
                         << " carZoom=" << *reinterpret_cast<const int*>(sa::addr::CarZoom);
            m_Output << " player=";
            point(pos);
            if (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, player))
            {
                engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, player, sa::tScriptOutput{0});
                m_Output << " car=" << engine.GetResult();
            }
            for (const auto& [ped, owner] : b.m_Peds.m_Peds.Entries())
                if (owner && b.IsPedValid(ped))
                {
                    const auto at = b.GetPosition(ped);
                    if ((at - pos).GetLength() < 60.f)
                    {
                        m_Output << " ped" << ped << "=";
                        point(at);
                        if (m_TestGestures.contains(ped))
                        {
                            const auto entity = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(ped);
                            auto clump = entity ? *reinterpret_cast<void**>(entity + 0x18) : nullptr;
                            if (clump)
                                for (const auto& clip : {m_TestGestures.at(ped), b.m_CutsceneMgr.m_JawClip})
                                {
                                    auto assoc = reinterpret_cast<tAssociationState*(__cdecl*)(void*, const char*)>(
                                        sa::addr::GetAssociation)(clump, clip.c_str());
                                    if (assoc)
                                        m_Output << " " << clip << "=" << assoc->amount << "," << assoc->time;
                                }
                        }
                    }
                }
            if (m_nShotCaptureAt && now >= m_nShotCaptureAt && m_nShotCaptures < 12)
            {
                const unsigned frame = 670000 + m_nShotCaptures++;
                m_Output << " frame=" << frame;
                VcsSnapshot(frame);
                m_nShotCaptureAt = 0;
            }
            m_Output << "\n" << std::flush;
        }
        if (manual && action == "animstyles")
        {
            // Capture the active host table, including styles registered by SALF.
            // A descriptor can be present while its IFP is streamed out.
            std::ofstream out(file.parent_path() / "animstyles.tsv");
            const auto styles = CAnimManager::HostStyles();
            for (size_t slot = 0; slot < styles.size(); ++slot)
            {
                const auto& def = styles[slot];
                const auto name = std::string_view(def.name, strnlen(def.name, sizeof(def.name)));
                const auto block = std::string_view(def.ifpName, strnlen(def.ifpName, sizeof(def.ifpName)));
                const int script = b.m_CutsceneMgr.m_Animations.ToScriptMoveGroup(int(slot));
                const bool ready = CAnimManager::IsMoveGroupLoaded(int(slot));
                for (unsigned n = 0; n < def.animsCount; ++n)
                {
                    const auto* clip = def.names ? def.names[n] : nullptr;
                    const auto id = def.data ? def.data[n].animId : -1;
                    out << slot << '\t' << name << '\t' << block << '\t' << n << '\t' << id << '\t'
                        << (clip ? clip : "") << '\t' << script << '\t' << ready << '\n';
                }
            }
            m_Output << "TEST animation styles=" << styles.size() << " written=" << bool(out.flush()) << "\n";
        }
        if (manual && (action == "inspect" || action == "rctravel"))
        {
            if (action == "inspect" && m_View.m_Ui)
            {
                std::string name;
                input >> name;
                int handle;
                if ((name == "ped" || name == "veh" || name == "global" || name == "local") && input >> handle)
                    m_View.m_Ui->System().RunCommand(name + " " + std::to_string(handle));
                else if (name == "subtitle")
                {
                    std::string key;
                    if (input >> key && key.size() <= 8 &&
                        std::all_of(key.begin(), key.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; }))
                        m_View.m_Ui->System().RunCommand(name + " " + key);
                }
                else if (name == "player" || name == "peds" || name == "cars" || name == "ground" ||
                         name == "remote" || name == "hud")
                    m_View.m_Ui->System().RunCommand(name);
            }
            else if (action == "rctravel")
            {
                const int remote = b.GetRemoteVehicle();
                CVector at{};
                if (remote >= 0 && input >> at.x >> at.y >> at.z && std::isfinite(at.GetLength()) &&
                    !*reinterpret_cast<unsigned short*>(sa::addr::ControlsDisabled))
                {
                    b.PlaceVehicle(remote, at, false);
                    float heading;
                    if (input >> heading && std::isfinite(heading))
                        engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, remote, heading);
                    m_Output << "TEST RC travel " << remote << " at " << at.x << "," << at.y << "," << at.z << "\n";
                }
            }
            input.close();
            std::error_code ec;
            fs::remove(file, ec);
            return;
        }
        if (manual && action == "press")
        {
            int index = -1;
            if (input >> index && index >= 4 && index < 20 && !*reinterpret_cast<bool*>(sa::addr::MenuActive))
            {
                int duration = 100;
                if (!(input >> duration))
                    duration = 100;
                duration = std::clamp(duration, 0, 15000);
                // Publish after SA polls the next pad sample. Writing NewState
                // here also copies it into OldState before the weapon task
                // can see the rising edge required by GetEnterTargeting.
                m_TestButtonsUntil[index] = now + duration;
                m_Output << "TEST press button=" << index << " duration=" << duration << " at=" << now << "\n";
            }
            input.close();
            std::error_code ec;
            fs::remove(file, ec);
            return;
        }
        if (*reinterpret_cast<unsigned short*>(sa::addr::ControlsDisabled) || b.m_bHudHidden)
            return;
        if (manual && (action == "tail" || action == "follow"))
        {
            int car;
            if (input >> car)
            {
                m_nTestPursuit = car;
                m_bFollowBehind = action == "follow";
                float gap;
                m_fFollowDistance = m_bFollowBehind && input >> gap && std::isfinite(gap)
                                        ? std::clamp(gap, 10.f, 100.f)
                                        : 16.f;
                m_fFollowHeight = 0.f;
                float height;
                if (m_bFollowBehind && input >> height && std::isfinite(height))
                {
                    const auto own = b.IsVehicleValid(m_nTestVehicle)
                        ? reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(m_nTestVehicle) : nullptr;
                    if (own && *reinterpret_cast<const int*>(own + sa::addr::VehicleSubType) == 3)
                        m_fFollowHeight = std::clamp(height, 0.f, 100.f);
                }
            }
        }
        if (m_nTestPursuit >= 0)
        {
            const auto car = m_nTestPursuit;
            if (car == m_nTestVehicle || !b.IsVehicleValid(car) || !b.IsVehicleValid(m_nTestVehicle) ||
                !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, player, m_nTestVehicle) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, car) || engine.ExecuteCommand(sa::COMMAND_IS_CAR_ON_FIRE, car))
                m_nTestPursuit = -1;
            else
            {
                // Move only the player. Keep the passenger side facing
                // the target during a drive-by and leave space on escort.
                const auto position = b.GetPosition(car, true);
                const auto distance = (position - b.GetPosition(m_nTestVehicle, true)).GetLength();
                engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, car, sa::tScriptOutput{0});
                const int hp = engine.GetResult();
                engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, m_nTestVehicle, sa::tScriptOutput{0});
                m_Output << "TEST tail car=" << car << " range=" << distance << " hp=" << hp
                         << " own=" << engine.GetResult();
                for (const auto& [ped, state] : b.m_Peds.m_State)
                    if (state.driveByTarget >= 0 && b.IsPedValid(ped))
                    {
                        engine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, ped, sa::tScriptOutput{0});
                        const auto weapon = engine.GetResult();
                        engine.ExecuteCommand(sa::COMMAND_GET_AMMO_IN_CHAR_WEAPON, ped, weapon, sa::tScriptOutput{0});
                        m_Output << " gun=" << weapon << " ammo=" << engine.GetResult();
                        if (b.IsPedValid(state.driveByTarget))
                        {
                            engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, state.driveByTarget, sa::tScriptOutput{0});
                            m_Output << " target=" << state.driveByTarget << " life=" << engine.GetResult();
                        }
                    }
                m_Output << "\n" << std::flush;
                const float nearest = m_bFollowBehind ? m_fFollowDistance - 6.f : 6.f;
                const float farthest = m_bFollowBehind ? m_fFollowDistance + 16.f : 14.f;
                const auto gap = position - b.GetPosition(m_nTestVehicle, true);
                const auto horizontal = m_fFollowHeight ? std::hypot(gap.x, gap.y) : distance;
                if (horizontal > farthest || horizontal < nearest ||
                    (m_fFollowHeight && std::abs(gap.z + m_fFollowHeight) > 3.f))
                {
                    engine.ExecuteCommand(sa::COMMAND_GET_OFFSET_FROM_CAR_IN_WORLD_COORDS, car,
                                          m_bFollowBehind ? 0.f : -8.f, m_bFollowBehind ? -m_fFollowDistance : -2.f, .25f,
                                          sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
                    CVector from{engine.GetFloatResult(0), engine.GetFloatResult(1), engine.GetFloatResult(2)};
                    engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEADING, car, sa::tScriptOutput{0});
                    const float heading = engine.GetFloatResult(0);
                    engine.ExecuteCommand(sa::COMMAND_GET_CAR_SPEED, car, sa::tScriptOutput{0});
                    const float speed = engine.GetFloatResult(0);
                    engine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, from.x, from.y);
                    if (distance > 80.f)
                        engine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, from.x, from.y, from.z);
                    if (m_fFollowHeight)
                        from.z = position.z + m_fFollowHeight;
                    engine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES, m_nTestVehicle, from.x, from.y, from.z);
                    engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, m_nTestVehicle, heading);
                    engine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, m_nTestVehicle, std::min(22.f, speed));
                }
            }
        }
        if (!manual)
            return;
        int id;
        CVector p{};
        if (action == "fork" && input >> id)
            testForkAxis = short(std::clamp(id, -128, 128));
        if ((action == "heading" || action == "speed") && b.IsVehicleValid(m_nTestVehicle) &&
            engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, player, m_nTestVehicle))
        {
            float value;
            engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, m_nTestVehicle, sa::tScriptOutput{0});
            if (engine.GetResult() == player && input >> value && std::isfinite(value))
                engine.ExecuteCommand(action == "heading" ? sa::COMMAND_SET_CAR_HEADING : sa::COMMAND_SET_CAR_FORWARD_SPEED,
                                      m_nTestVehicle, value);
        }
        if (action == "ground" && input >> p.x >> p.y >> p.z && std::isfinite(p.GetLength()))
            b.Ground(p, "probe");
        if (action == "travel" && input >> p.x >> p.y >> p.z && std::isfinite(p.GetLength()))
            m_Contact = p;
        if (action == "hold" || action == "continue")
            m_bHoldContacts = action == "hold";
        if (action == "preview" && input >> id && id >= 0 && size_t(id) + 1 < m_Image.m_Offsets.size() &&
            !m_bPreviewMission && b.m_bHandedOff && !b.m_nArea && b.m_nMissionFlag >= 0 &&
            !m_pScripts->m_VM.m_aScriptSpace.at(b.m_nMissionFlag).AsInt())
        {
            // Isolated segment playback cannot unlock or save a campaign.
            // Use the same verified disc loader and entry point as 0289.
            auto& vm = m_pScripts->m_VM;
            if (std::none_of(vm.m_Active.begin(), vm.m_Active.end(), [](const auto& t) { return t->m_bMissionScoped; }))
            {
                m_bPreviewMission = m_bHoldContacts = true;
                m_Output << "PREVIEW segment=" << id << " checkpoint=disabled\n" << std::flush;
                m_Image.LoadMission(id);
                vm.StartNewScript(m_Image.m_Offsets[id], id).m_Name = "mission" + std::to_string(id);
            }
        }
        if (action == "pickup")
            for (const auto& [handle, point] : b.m_SavePickups)
                if (point.area == b.m_nArea)
                {
                    m_Contact = point.at - CVector{0.f, 0.f, 1.f};
                    break;
                }
        if (manual && action == "equip" && input >> id && id > 0 && id <= 46 && b.IsPedValid(player) &&
            !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, player) &&
            engine.ExecuteCommand(sa::COMMAND_HAS_CHAR_GOT_WEAPON, player, id))
        {
            engine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, player, id);
            engine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, player, sa::tScriptOutput{0});
            m_Output << "TEST equip weapon=" << engine.GetResult() << "\n";
        }
        if (action == "face" && input >> p.x >> p.y >> p.z && b.IsPedValid(player) &&
            !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, player))
        {
            auto delta = p - b.GetPosition(player);
            if (std::hypot(delta.x, delta.y) > .01f)
            {
                const auto index = *reinterpret_cast<const u8*>(sa::addr::ActiveCam);
                const auto offset = index * sa::addr::CamSize;
                const auto mode = index < 3 ? *reinterpret_cast<const uint16_t*>(sa::addr::CameraMode + offset) : 0;
                if (mode == 46 || mode == 7 || mode == 8 || mode == 40 || mode == 45 || mode == 51 || mode == 52)
                {
                    // Move the viewfinder only. Native aiming, zoom, film,
                    // shutter, visibility and subject tests remain active.
                    delta = p - CCoronas::CameraPosition();
                    *reinterpret_cast<float*>(sa::addr::CamVerticalAngle + offset) =
                        std::atan2(delta.z, std::hypot(delta.x, delta.y));
                    *reinterpret_cast<float*>(sa::addr::CamHorizontalAngle + offset) = std::atan2(-delta.y, -delta.x);
                }
                else
                {
                    engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, player, delta.Heading());
                    engine.ExecuteCommand(sa::COMMAND_SET_CAMERA_BEHIND_PLAYER);
                }
                m_Output << "TEST face " << delta.Heading() << " camera=" << mode << "\n";
            }
        }
        if (action == "fire" && input >> p.x >> p.y >> p.z && b.IsPedValid(player))
        {
            // Use the player's ammunition and SA's normal aim and hit tests.
            auto delta = p - b.GetPosition(player);
            int burst = 1200;
            if (!(input >> burst))
                burst = 1200;
            burst = std::clamp(burst, 200, 10000);
            for (int weapon : {31, 30, 29, 28, 27, 24, 22})
            {
                engine.ExecuteCommand(sa::COMMAND_GET_AMMO_IN_CHAR_WEAPON, player, weapon, sa::tScriptOutput{0});
                if (engine.GetResult() <= 0)
                    continue;
                m_Output << "TEST fire weapon=" << weapon << " ammo=" << engine.GetResult() << " at "
                         << p.x << "," << p.y << "," << p.z << "\n";
                engine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, player, weapon);
                engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, player, delta.Heading());
                engine.ExecuteCommand(sa::COMMAND_TASK_SHOOT_AT_COORD, player, p.x, p.y, p.z, burst);
                break;
            }
        }
        if (action == "door" || action == "status")
        {
            auto pos = b.GetPosition(player);
            float best = 60.f;
            for (const auto& gate : b.m_EntryExitMgr.m_Gates)
            {
                const auto distance = (gate.entry - pos).GetLength();
                if (distance > best || !b.m_EntryExitMgr.IsEntryExitActive(gate))
                    continue;
                if (action == "door")
                {
                    best = distance;
                    m_Contact = gate.entry;
                }
                m_Output << "TEST doorway " << gate.name << " pos=" << gate.entry.x << "," << gate.entry.y
                         << "," << gate.entry.z << " distance=" << distance << "\n";
            }
        }
        if (action == "engage" && input >> id && id != player && (id == -1 || b.IsPedValid(id)))
        {
            m_nTestOpponent = id;
            m_Output << "TEST selected opponent=" << id << "\n";
        }
        if (action == "markers")
        {
            std::string mode;
            if (input >> mode && (mode == "on" || mode == "off"))
            {
                m_bTestMarkers = mode == "on";
                if (!m_bTestMarkers)
                {
                    m_Contact.reset();
                    m_TestCheckpoint.reset();
                }
                m_Output << "TEST marker travel=" << m_bTestMarkers << "\n";
            }
        }
        if (action == "guard")
        {
            CVector point;
            float radius;
            if (input >> point.x >> point.y >> point.z >> radius && radius > 0.f && radius < 500.f)
            {
                m_TestGuard = point;
                m_fTestGuardRange = radius;
                m_bTestRiders = false;
                m_bTestHiddenTargets = m_bTestCombat = true;
                m_Output << "TEST guard " << point.x << "," << point.y << "," << point.z << " radius=" << radius << "\n";
            }
        }
        if (manual && action == "god")
        {
            std::string mode;
            if (input >> mode && (mode == "off" || mode == "on"))
            {
                m_bTestGod = mode == "on" && host::InstallPedDamageFilter();
                m_Output << "TEST god=" << m_bTestGod << " damageEventsBlocked=" << m_nTestHitsBlocked << "\n";
            }
        }
        if (action == "combat")
        {
            std::string mode;
            if (input >> mode && (mode == "on" || mode == "off" || mode == "all" || mode == "riders"))
            {
                m_TestGuard.reset();
                m_bTestHiddenTargets = mode == "all";
                m_bTestRiders = mode == "riders";
                m_bTestCombat = mode != "off";
                m_Output << "TEST combat assist=" << m_bTestCombat << "\n";
            }
        }
        if (manual && action == "hover")
        {
            if (!m_TestHover)
                m_HoverVelocity = {};
            m_TestHover.reset();
            m_nHoverRef = -1;
            if (input >> p.x >> p.y >> p.z && std::isfinite(p.GetLength()))
            {
                float speed = 25.f;
                m_fHoverSpeed = input >> speed && std::isfinite(speed) ? std::clamp(speed, 1.f, 60.f) : 25.f;
                m_TestHover = p;
            }
        }
        if (manual && (action == "hovercar" || action == "hoverobject") &&
            input >> id >> p.z && std::isfinite(p.z) && id > 0 && id != m_nTestVehicle)
        {
            m_bHoverCar = action == "hovercar";
            m_nHoverRef = id;
            m_fHoverSpeed = 40.f;
            // Optional world-space offset lets a side gunner face the tracked entity.
            float x = 0.f, y = 0.f;
            if (input >> x >> y && std::isfinite(x) && std::isfinite(y))
                m_TestHover = CVector{x, y, p.z};
            else
                m_TestHover = CVector{0.f, 0.f, p.z};
        }
        if (action == "airfire")
        {
            std::string mode;
            if (input >> mode && (mode == "on" || mode == "off"))
            {
                m_bTestAirFire = mode == "on";
                m_nAirTarget = -1;
                if (m_bTestAirFire && input >> id && b.IsVehicleValid(id))
                    m_nAirTarget = id;
            }
        }
        if (action == "hose")
        {
            std::string mode;
            if (input >> mode && (mode == "on" || mode == "off"))
                m_bTestHose = mode == "on";
        }
        if (action == "aim" && input >> id && b.IsPedValid(id) && b.IsPedValid(player))
        {
            engine.ExecuteCommand(sa::COMMAND_TASK_AIM_GUN_AT_CHAR, player, id, 6000);
            m_Output << "TEST aim " << id << "\n";
        }
        if (action == "approach" && input >> id && b.IsPedValid(id))
            m_Contact = b.GetPosition(id) + CVector{2.f, 0.f, 0.f};
        if (manual && action == "doorcheck" && input >> id && b.IsVehicleValid(id))
        {
            const auto car = reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetVehicle)(id);
            const auto position = reinterpret_cast<CVector*(__cdecl*)(CVector*, void*, int)>(
                sa::addr::GetPositionToOpenCarDoor);
            // Exercise the unassigned door between two real front door queries.
            for (int door : {10, -1, 8})
            {
                CVector point{};
                const auto result = position(&point, car, door);
                const float distance = (point - b.GetPosition(id, true)).GetLength();
                m_Output << "TEST doorcheck vehicle=" << id << " door=" << door << " distance=" << distance
                         << " valid=" << (result == &point && std::isfinite(distance) && distance < 20.f) << "\n";
            }
        }
        if (action == "jack" && input >> id && b.IsVehicleValid(id) && b.IsPedValid(player) &&
            !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, player) &&
            !engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, id))
            engine.ExecuteCommand(sa::COMMAND_TASK_ENTER_CAR_AS_DRIVER, player, id, 10000);
        if (action == "enter" && input >> id && b.IsVehicleValid(id))
        {
            engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, id, sa::tScriptOutput{0});
            if (engine.GetResult() <= 0 && !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, player))
            {
                m_nTestVehicle = id;
                m_bEnterTestVehicle = true;
            }
        }
        if (action == "leave" && engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, player))
            engine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_ANY_CAR, player);
        if (action == "block" && input >> id && id != m_nTestVehicle &&
            b.IsVehicleValid(id) && b.IsVehicleValid(m_nTestVehicle) &&
            engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, player, m_nTestVehicle))
        {
            m_nTestPursuit = -1;
            engine.ExecuteCommand(sa::COMMAND_GET_CAR_SPEED, id, sa::tScriptOutput{0});
            const float lead = std::clamp(8.f + engine.GetFloatResult(0), 10.f, 36.f);
            engine.ExecuteCommand(sa::COMMAND_GET_OFFSET_FROM_CAR_IN_WORLD_COORDS, id, 0.f, lead, 0.f,
                                  sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
            m_Contact = CVector{engine.GetFloatResult(0), engine.GetFloatResult(1), engine.GetFloatResult(2)};
            engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEADING, id, sa::tScriptOutput{0});
            engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, m_nTestVehicle, engine.GetFloatResult(0) + 90.f);
        }
        if (action == "ram" && input >> id && id != m_nTestVehicle &&
            b.IsVehicleValid(id) && b.IsVehicleValid(m_nTestVehicle) &&
            engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, player, m_nTestVehicle))
        {
            const auto target = b.GetPosition(id, true);
            auto delta = target - b.GetPosition(m_nTestVehicle, true);
            delta.z = 0.f;
            if (delta.GetLength() > .01f)
            {
                // Approach with the actual player's vehicle. Native physics
                // handles collision, contact detection and damage to both cars.
                auto from = target - delta * (11.f / delta.GetLength());
                engine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, from.x, from.y);
                engine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, from.x, from.y, from.z);
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES, m_nTestVehicle, from.x, from.y, from.z);
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, m_nTestVehicle, delta.Heading());
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, m_nTestVehicle, 30.f);
            }
        }
        if (action == "status")
        {
            for (auto [object, owner] : b.m_Objects.m_Objects.Entries())
            {
                if (!b.IsObjectValid(object))
                    continue;
                engine.ExecuteCommand(sa::COMMAND_GET_OBJECT_COORDINATES, object, sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
                auto obj = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetObjectFromPool)(object);
                m_Output << "TEST object " << object << " at " << engine.GetFloatResult(0) << "," << engine.GetFloatResult(1)
                         << "," << engine.GetFloatResult(2);
                if (obj)
                    m_Output << " health=" << *reinterpret_cast<const float*>(obj + sa::addr::ObjectHealth);
                m_Output << "\n";
            }
            for (const auto& [ped, state] : b.m_Peds.m_State)
            {
                if (!b.IsPedValid(ped))
                    continue;
                auto pos = b.GetPosition(ped);
                engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, ped, sa::tScriptOutput{0});
                const int life = engine.GetResult();
                const bool dead = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped);
                const bool aboard = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped);
                m_Output << "TEST ped " << ped << " type=" << state.scriptType << " life=" << life << " dead=" << dead
                         << " aboard=" << aboard << " at " << pos.x << "," << pos.y << "," << pos.z
                         << " leader=" << state.leader << " follow=" << state.followTask << "\n";
                if (state.streamedMoveGroup >= 0)
                {
                    auto actor = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(ped);
                    auto clump = actor ? *reinterpret_cast<void**>(actor + sa::addr::EntityClump) : nullptr;
                    for (unsigned slot = 0; clump && slot < 4; ++slot)
                    {
                        auto clip = b.m_CutsceneMgr.m_Animations.MoveClip(state.streamedMoveGroup, slot);
                        auto assoc = clip ? reinterpret_cast<tAssociationState*(__cdecl*)(void*, const char*)>(
                            sa::addr::GetAssociation)(clump, clip->clip.c_str()) : nullptr;
                        if (assoc && assoc->amount > 0.f)
                            m_Output << "TEST movement ped=" << ped << " clip=" << clip->clip
                                     << " weight=" << assoc->amount << " time=" << assoc->time << "\n";
                    }
                }
            }
            for (auto& script : m_pScripts->m_VM.m_Active)
                if (script->m_bMissionScoped)
                    m_Output << "TEST thread " << std::hex << script->m_nCurrentIP << std::dec << "\n";
            for (auto [car, owner] : b.m_Vehicles.m_Cars.Entries())
            {
                if (!b.IsVehicleValid(car))
                    continue;
                auto pos = b.GetPosition(car, true);
                engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, car, sa::tScriptOutput{0});
                const int driver = engine.GetResult();
                engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, car, sa::tScriptOutput{0});
                m_Output << "TEST vehicle " << car << " driver=" << driver << " health=" << engine.GetResult() << " at "
                         << pos.x << "," << pos.y << "," << pos.z;
                engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEADING, car, sa::tScriptOutput{0});
                m_Output << " heading=" << engine.GetFloatResult(0);
                if (auto entity = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(car))
                    if (auto handling = *reinterpret_cast<u8**>(entity + sa::addr::VehicleHandling))
                        m_Output << " mass=" << *reinterpret_cast<float*>(entity + sa::addr::PhysicalMass)
                                 << " turn=" << *reinterpret_cast<float*>(entity + sa::addr::PhysicalTurnMass)
                                 << " gears=" << int(handling[sa::addr::HandlingGears])
                                 << " accel=" << *reinterpret_cast<float*>(handling + sa::addr::HandlingAcceleration);
                engine.ExecuteCommand(sa::COMMAND_GET_CAR_MODEL, car, sa::tScriptOutput{0});
                if (engine.GetResult() == 530)
                    if (auto ptr = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(car))
                        m_Output << " lift=" << *reinterpret_cast<uint16_t*>(ptr + sa::addr::MiscComponentAngleOffset);
                m_Output << "\n";
            }
        }
        input.close();
        std::error_code ec;
        fs::remove(file, ec);
        m_Output << "TEST input " << action << "\n" << std::flush;
    }

    void CGame::TestHover()
    {
        auto& world = *m_pWorld;
        auto& engine = world.m_ScriptEngine;
        const int own = m_nTestVehicle;
        auto* heli = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(own);
        if (!heli || *reinterpret_cast<const int*>(heli + sa::addr::VehicleSubType) != 3 ||
            engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, own))
        {
            m_TestHover.reset();
            return;
        }
        auto target = *m_TestHover;
        CVector lead{};
        if (m_nHoverRef >= 0)
        {
            if (m_nHoverRef == own ||
                !(m_bHoverCar ? world.IsVehicleValid(m_nHoverRef) : world.IsObjectValid(m_nHoverRef)))
            {
                m_TestHover.reset();
                return;
            }
            engine.ExecuteCommand(m_bHoverCar ? sa::COMMAND_GET_CAR_COORDINATES : sa::COMMAND_GET_OBJECT_COORDINATES,
                                  m_nHoverRef, sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
            target = target + CVector{engine.GetFloatResult(0), engine.GetFloatResult(1), engine.GetFloatResult(2)};
            auto* entity = reinterpret_cast<u8*(__cdecl*)(int)>(
                m_bHoverCar ? sa::addr::GetVehicle : sa::addr::GetObjectFromPool)(m_nHoverRef);
            if (entity)
            {
                // Follow the velocity of the actual carrier while approaching a load.
                auto* carrier = *reinterpret_cast<u8**>(entity + sa::addr::AttachedToOffset);
                lead = *reinterpret_cast<const CVector*>((carrier ? carrier : entity) + sa::addr::MoveSpeedOffset);
                if (!std::isfinite(lead.GetLength()) || lead.GetLength() > 1.2f)
                    lead = {};
                lead = lead * 50.f;
            }
            if (world.m_Winch.GetCargo(world, own, m_bHoverCar) == m_nHoverRef)
            {
                target = world.GetPosition(own, true);
                m_TestHover = target;
                m_nHoverRef = -1;
                lead = {};
            }
        }
        const auto delta = target - world.GetPosition(own, true);
        if (!std::isfinite(delta.GetLength()))
            return;
        // Accelerate gradually in the horizontal plane so that a suspended
        // load doesn't receive a full cruise-speed impulse in one physics step.
        const float range = std::hypot(delta.x, delta.y);
        const float accel = world.m_Winch.GetCargo(world, own, false) >= 0 ||
                            world.m_Winch.GetCargo(world, own, true) >= 0 ? 5.f : 14.f;
        const float speed = std::min({m_fHoverSpeed, std::sqrt(1.5f * accel * range), 2.f * range});
        const auto desired = lead + delta * (speed / std::max(.01f, range));
        const auto diff = desired - m_HoverVelocity;
        const float dt = std::clamp(*reinterpret_cast<float*>(sa::addr::TimeStep) / 50.f, .001f, .1f);
        m_HoverVelocity = m_HoverVelocity + diff * std::min(1.f, dt * accel / std::max(.001f, std::hypot(diff.x, diff.y)));
        m_HoverVelocity.z = std::clamp(delta.z * 2.5f, -std::min(6.f, m_fHoverSpeed), m_fHoverSpeed);
        engine.ExecuteCommand(sa::COMMAND_SET_VEHICLE_QUATERNION, own, 0.f, 0.f, 0.f, 1.f);
        *reinterpret_cast<CVector*>(heli + sa::addr::TurnSpeedOffset) = {};
        *reinterpret_cast<CVector*>(heli + sa::addr::MoveSpeedOffset) = m_HoverVelocity * (1.f / 50.f);
    }

    void CGame::TestAircraftGuns(uint64_t now)
    {
        auto& world = *m_pWorld;
        auto& engine = world.m_ScriptEngine;
        const int own = m_nTestVehicle;
        auto heli = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(own);
        if (!heli || *reinterpret_cast<const int*>(heli + sa::addr::VehicleSubType) != 3 ||
            engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, own))
            return;
        const auto origin = world.GetPosition(own, true);
        CVector aim{};
        float range = 100.f;
        int target = -1;
        if (m_nAirTarget >= 0 && m_nAirTarget != own && world.IsVehicleValid(m_nAirTarget) &&
            !engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, m_nAirTarget))
        {
            target = m_nAirTarget;
            aim = world.GetPosition(target, true);
            range = (aim - origin).GetLength();
        }
        else
        {
            m_nAirTarget = -1;
            for (const auto& [blip, ped] : m_TestTargets)
            {
                if (m_HiddenTestBlips.contains(blip) || !world.m_Markers.HasBlip(blip) ||
                    !world.IsPedValid(ped) || ped == world.m_Player.m_nActor ||
                    engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) ||
                    engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, own))
                    continue;
                const auto at = world.GetPosition(ped);
                const auto distance = (at - origin).GetLength();
                if (distance < range)
                {
                    range = distance;
                    target = ped;
                    aim = at;
                }
            }
            if (target >= 0)
            {
                const auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(target);
                if (ped && *reinterpret_cast<void**>(ped + sa::addr::EntityClump))
                {
                    CVector torso{};
                    constexpr int spine1 = 3;
                    reinterpret_cast<void(__thiscall*)(void*, CVector&, int, bool)>(
                        sa::addr::GetTransformedBonePosition)(ped, torso, spine1, true);
                    if ((torso - aim).GetLength() < 4.f)
                        aim = torso;
                }
            }
        }
        if (target < 0 || range < 6.f || range > 100.f || !std::isfinite(range))
            return;

        // Offset the pilot's aim for the real gun mount. SA owns the trigger
        // cooldown, weapon, muzzle effects, obstruction tests and damage.
        CVector mount{};
        reinterpret_cast<CVector*(__thiscall*)(void*, CVector*, int)>(sa::addr::GetPlaneGunsPosition)(
            heli, &mount, 0);
        const auto delta = aim - origin;
        const auto horizontal = std::hypot(delta.x, delta.y);
        if (horizontal < 4.f)
            return;
        const auto yaw = .5f * (std::atan2(-delta.x, delta.y) +
                                 std::asin(std::clamp(mount.x / horizontal, -.9f, .9f)));
        const auto pitch = .5f * (std::atan2(delta.z, horizontal) -
                                   std::asin(std::clamp(mount.z / range, -.9f, .9f)));
        if (!std::isfinite(yaw) || !std::isfinite(pitch))
            return;
        engine.ExecuteCommand(sa::COMMAND_SET_VEHICLE_QUATERNION, own,
                              std::cos(yaw) * std::sin(pitch), std::sin(yaw) * std::sin(pitch),
                              std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch));
        reinterpret_cast<void(__thiscall*)(void*)>(sa::addr::FirePlaneGuns)(heli);
        if (now >= m_nNextAirReport)
        {
            m_nNextAirReport = now + 1000;
            engine.ExecuteCommand(m_nAirTarget >= 0 ? sa::COMMAND_GET_CAR_HEALTH : sa::COMMAND_GET_CHAR_HEALTH,
                                  target, sa::tScriptOutput{0});
            m_Output << "TEST airfire target=" << target << " range=" << range << " hp=" << engine.GetResult()
                     << " mount=" << mount.x << "," << mount.y << "," << mount.z << "\n";
        }
    }

    bool CGame::TestCombat(uint64_t now)
    {
        // Drive SA tasks on the player using the script's live targets and the
        // player's actual inventory. Only the game can decide hits and deaths.
        if (!m_bTestCombat || (m_TestTargets.empty() && m_nTestOpponent < 0))
            return false;
        auto& world = *m_pWorld;
        const int actor = world.m_Player.m_nActor;
        auto& engine = world.m_ScriptEngine;
        if (world.m_Peds.m_Attached.contains(actor))
        {
            // Never use on-foot travel or shooting tasks while strapped to a moving vehicle.
            // Aim through the active camera. SA retains its pitch, yaw, fire rate and hit tests.
            const auto index = *reinterpret_cast<const u8*>(sa::addr::ActiveCam);
            const auto offset = index * sa::addr::CamSize;
            if (index >= 3 || *reinterpret_cast<const uint16_t*>(sa::addr::CameraMode + offset) != 45 ||
                *reinterpret_cast<const bool*>(sa::addr::MenuActive) || !world.m_bHandedOff)
                return true;
            const auto eye = CCoronas::CameraPosition();
            int opponent = -1;
            float best = 120.f;
            for (auto [blip, ped] : m_TestTargets)
            {
                if (ped == actor || !world.m_Markers.HasBlip(blip) || !world.IsPedValid(ped) ||
                    (m_HiddenTestBlips.contains(blip) && !m_bTestHiddenTargets) ||
                    engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped))
                    continue;
                const float distance = (world.GetPosition(ped) - eye).GetLength();
                if (distance > 120.f)
                    continue;
                // Rotate after a burst so cover or a limited traverse cannot pin aim on one target.
                if (ped == m_nLastTarget && now < m_nNextAction)
                {
                    opponent = ped;
                    break;
                }
                const float score = distance + (ped == m_nLastTarget ? 120.f : 0.f);
                if (opponent == -1 || score < best)
                {
                    opponent = ped;
                    best = score;
                }
            }
            if (m_nTestOpponent >= 0 && world.IsPedValid(m_nTestOpponent) &&
                !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, m_nTestOpponent))
                opponent = m_nTestOpponent;
            if (opponent < 0)
                return true;
            auto delta = world.GetPosition(opponent) - eye;
            if (!engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, opponent))
                delta.z += .3f;
            if (opponent != m_nLastTarget || now >= m_nNextAction)
            {
                engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, opponent, sa::tScriptOutput{0});
                m_Output << "TEST mounted target=" << opponent << " range=" << delta.GetLength()
                         << " hp=" << engine.GetResult() << "\n";
                m_nLastTarget = opponent;
                m_nNextAction = now + 1550;
            }
            *reinterpret_cast<float*>(sa::addr::CamVerticalAngle + offset) =
                std::atan2(delta.z, std::hypot(delta.x, delta.y));
            *reinterpret_cast<float*>(sa::addr::CamHorizontalAngle + offset) = std::atan2(-delta.y, -delta.x);
            const auto& front = *reinterpret_cast<const CVector*>(sa::addr::CamFront + offset);
            if ((delta - front * delta.GetLength()).GetLength() < 1.2f)
                m_TestButtonsUntil[17] = now + 30;
            return true;
        }
        // An interrupted burst on a defeated enemy should not block the
        // next real target for the remainder of the requested task duration.
        if (now < m_nNextAction &&
            (m_nLastTarget < 0 || (world.IsPedValid(m_nLastTarget) &&
                                   !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, m_nLastTarget))))
            return true;
        const CVector from = world.GetPosition(actor);
        int target = -1;
        float distance = 1.e6f;
        for (auto [blip, ped] : m_TestTargets)
        {
            if ((!m_bTestHiddenTargets && m_HiddenTestBlips.contains(blip)) ||
                !world.m_Markers.HasBlip(blip) || !world.IsPedValid(ped) ||
                (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped) &&
                 !(m_bTestRiders && IsExposedRider(world, ped))))
                continue;
            engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, ped, sa::tScriptOutput{0});
            if (engine.GetResult() <= 0 || engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped))
                continue;
            const auto position = world.GetPosition(ped);
            const float range = (position - m_TestGuard.value_or(from)).GetLength();
            if (m_TestGuard && range > m_fTestGuardRange)
                continue;
            if (range < distance)
            {
                target = ped;
                distance = range;
            }
        }
        if (target >= 0 && m_TestGuard)
            distance = (world.GetPosition(target) - from).GetLength();
        // Select an opponent by live ped handle, including an occupant when
        // only their vehicle is marked. Use the same ammo, LOS and firing tasks.
        if (m_nTestOpponent >= 0)
        {
            if (world.IsPedValid(m_nTestOpponent) && m_nTestOpponent != actor &&
                !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, m_nTestOpponent))
            {
                target = m_nTestOpponent;
                distance = (world.GetPosition(target) - from).GetLength();
            }
            else
                m_nTestOpponent = -1;
        }
        if (target < 0)
            return false;
        if (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor))
        {
            if (CFileMgr::HasArgument(" -stories-campaign-test"))
                for (const auto& [ped, state] : world.m_Peds.m_State)
                    if (state.driveByTarget == target && world.IsPedValid(ped))
                        return false;
            engine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_ANY_CAR, actor);
            m_nNextAction = now + 2400;
            return true;
        }
        // Reissuing a use-gun task every tick during an empty magazine
        // keeps SA's reload animation from completing (0x73DDF9). Release
        // the trigger and leave movement alone until CWeapon::Update finishes.
        if (auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(actor))
        {
            const int slot = ped[sa::addr::PedActiveWeaponSlot];
            if (slot == 3 || slot == 4 || slot == 5)
            {
                const auto& gun = reinterpret_cast<const tWeapon*>(ped + sa::addr::PedWeapons)[slot];
                if (gun.state == 2 && gun.total && !gun.clip)
                {
                    m_nNextAction = now + (slot == 3 ? 40 : 250);
                    if (slot != 3)
                        m_nLastTarget = -1;
                    return true;
                }
            }
        }
        auto at = world.GetPosition(target);
        // GET_CHAR_COORDINATES returns the vehicle origin while seated. Select
        // a firing position from the rider's upper body when it is streamed.
        const bool seated = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, target);
        if (seated)
        {
            auto rider = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(target);
            if (rider && *reinterpret_cast<void**>(rider + sa::addr::EntityClump))
            {
                CVector torso{};
                constexpr int spine1 = 3;
                reinterpret_cast<void(__thiscall*)(void*, CVector&, int, bool)>(
                    sa::addr::GetTransformedBonePosition)(rider, torso, spine1, true);
                if ((torso - at).GetLength() < 3.f)
                {
                    at = torso;
                    distance = (at - from).GetLength();
                }
            }
        }
        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, target, sa::tScriptOutput{0});
        int hp = engine.GetResult();
        int weapon = 0, ammo = 0;
        for (int type : {31, 30, 29, 28, 27, 26, 25, 24, 22})
        {
            engine.ExecuteCommand(sa::COMMAND_GET_AMMO_IN_CHAR_WEAPON, actor, type, sa::tScriptOutput{0});
            if (engine.GetResult() > 0)
            {
                weapon = type;
                ammo = engine.GetResult();
                break;
            }
        }
        if (!ammo)
            for (int type = 9; type > 0; --type)
                if (engine.ExecuteCommand(sa::COMMAND_HAS_CHAR_GOT_WEAPON, actor, type))
                {
                    weapon = type;
                    break;
                }
        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_ARMOUR, actor, sa::tScriptOutput{0});
        const int armour = engine.GetResult();
        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, actor, sa::tScriptOutput{0});
        m_Output << "TEST target=" << target << " range=" << distance << " hp=" << hp << " ammo=" << ammo
                 << " weapon=" << weapon << " armour=" << armour << " health=" << engine.GetResult()
                 << " player=" << from.x << "," << from.y << "," << from.z
                 << " pos=" << at.x << "," << at.y << "," << at.z << "\n" << std::flush;
        // Break a blocked line of fire before spending the whole magazine
        // on cover or hitting another character who walks into the shot.
        const bool blocked = target == m_nLastTarget && hp == m_nLastTargetHealth;
        m_nLastTarget = target;
        m_nLastTargetHealth = hp;
        const bool rifle = weapon == 30 || weapon == 31;
        // In the campaign lab approach before firing. Long bursts across
        // the objective can hit friendly actors between the player and a blip.
        const bool campaign = CFileMgr::HasArgument(" -stories-campaign-test");
        const bool shotgun = weapon >= 25 && weapon <= 27;
        // A fast rider can cover more than five metres during the approach delay.
        const float campaignRange = seated && rifle ? 18.f : 10.f;
        const float range = !ammo ? 1.5f : shotgun ? 3.8f : campaign ? campaignRange : rifle ? 36.f : 12.f;
        if (distance > range || (ammo && blocked && distance > 0.1f) || (shotgun && distance > .1f &&
            (distance < 1.55f || std::abs(at.z - from.z) > .45f)))
        {
            auto direction = (from - at) * (1.f / distance);
            // A closer point on the same ray can still be behind cover.
            // Try a flank after an ineffective burst, then take a fresh shot.
            if (ammo && blocked)
                direction = CVector{-direction.y, direction.x, 0.f};
            // Close the distance after an ineffective burst. Circling at the
            // same radius can put every shot into the same piece of cover.
            const float flank = std::clamp(distance * .4f, 2.5f, 6.f);
            const float radius = !ammo ? .92f : shotgun ? 2.8f : blocked ? flank : campaign ? 5.f : rifle ? 24.f : 7.f;
            auto offset = direction * radius;
            engine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, at.x, at.y);
            CVector standPoint;
            if (FindFiringPosition(at, offset, standPoint, shotgun, seated))
            {
                m_nLastTarget = -1;
                if (CWorld::HasExplicitHeight(standPoint))
                    world.PlaceDeep(CWorld::NativeEntity::Ped, actor, standPoint, false);
                else
                    engine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES_NO_OFFSET, actor,
                                          standPoint.x, standPoint.y, standPoint.z);
                engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, actor, (at - standPoint).Heading());
                if (campaign && !world.m_Camera.m_bPendingPan && !world.m_Camera.m_nDuration)
                    engine.ExecuteCommand(sa::COMMAND_SET_CAMERA_BEHIND_PLAYER);
                m_nNextAction = now + (shotgun ? 65 : 180);
                return true;
            }
            // Do not empty a magazine into cover when no firing point is reachable.
            // Occupants can still be targeted through their own vehicle's windows.
            if (campaign && ammo && seated && distance > range)
            {
                m_nNextAction = now + 120;
                return true;
            }
            if (campaign && ammo && !seated)
            {
                const auto clear = reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, bool, bool,
                    bool, bool, bool, bool, bool)>(sa::addr::GetIsLineOfSightClear);
                if (!clear(from + CVector{0.f, 0.f, .55f}, at + CVector{0.f, 0.f, .18f},
                           true, true, false, true, true, false, false))
                {
                    m_nNextAction = now + 500;
                    return true;
                }
            }
        }
        if (ammo > 0)
        {
            engine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, actor, weapon);
            engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, actor, (at - from).Heading());
            // Avoid the use-gun task's point-blank melee transition when
            // aiming a shotgun. Let CWeapon::Fire handle one trigger pull.
            if (!shotgun)
                engine.ExecuteCommand(sa::COMMAND_TASK_SHOOT_AT_CHAR, actor, target, 650);
            if (distance > 0.1f)
                FireTestWeapon(actor, target, from, at, (at - from) * (1.f / distance), false);
        }
        else
        {
            engine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, actor, sa::tScriptOutput{0});
            if (engine.GetResult() != weapon)
                engine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, actor, weapon);
            if ((weapon && campaign) || m_bTestLiberty)
            {
                engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, actor, (at - from).Heading());
                SwingWeapon(actor, target);
                m_nNextAction = now + 175;
                return true;
            }
            engine.ExecuteCommand(sa::COMMAND_TASK_KILL_CHAR_ON_FOOT, actor, target);
        }
        m_nNextAction = now + (shotgun ? 225 : ammo ? (campaign ? 410 : 745) : 2300);
        return true;
    }

    // Only publish data prepared by the real SCM save menu. A world
    // snapshot between missions has not run the PS2 pre-save routine.
    void CGame::CampaignCheckpoint()
    {
        const auto& bytes = CGenericGameStorage::ms_PendingWrite;
        CGenericGameStorage::ms_bCommitted = false;
        try
        {
            Require(!m_bPreviewMission, "isolated segment cannot create a campaign checkpoint");
            const auto dir = fs::path(CFileMgr::Build) / "campaign-lab";
            fs::create_directories(dir);
            Require(!fs::is_symlink(dir) && fs::canonical(dir) == fs::absolute(dir), "invalid lab checkpoint path");
            const auto player = save::Unpack(bytes);
            save::Commit(dir, 1, bytes, fs::exists(save::Path(dir, 1)));
            CGenericGameStorage::ms_bCommitted = true;
            m_Output << "TEST checkpoint " << player.lastMission << " bytes=" << bytes.size() << "\n" << std::flush;
        }
        catch (const std::exception& error)
        {
            m_Output << "TEST checkpoint failed " << error.what() << "\n" << std::flush;
        }
        CGenericGameStorage::ms_bFinished = true;
    }

    void CGame::MissionTest()
    {
        swimTest = false;
        const bool resumed = m_bRestored && CFileMgr::HasArgument(" -stories-campaign-resume");
        if (!m_bTestMission || (!resumed && !m_pScripts->GetMissionRequests(7)))
            return;
        TraceHudFrame(m_Output, m_nPhase);
        auto& b = *m_pWorld;
        const auto& pager = b.m_Hud.m_Pager;
        // Observe native HUD transitions independently of the VM's decisions.
        const int help = *reinterpret_cast<const int*>(sa::addr::HelpMessageState);
        if (help != m_nTestHelpState)
        {
            m_nTestHelpState = help;
            m_Output << "HELP_TEST ms=" << m_pScripts->m_VM.m_nClock << " state=" << help
                     << " pager=" << pager.IsDisplayed() << "\n" << std::flush;
        }
        if (pager.Count() && pager.Offset() < 5.f)
        {
            const auto line = pager.Display();
            const size_t first = line.find_first_not_of(' ');
            if (first != std::string::npos && (first == 0 || first == 7))
            {
                unsigned id = 660000 + (m_pScripts->GetMissionRequests(44) ? 10 : 0) + unsigned(first);
                if (m_Captures.insert(id).second)
                {
                    VcsSnapshot(id);
                    m_Output << "PAGER_TEST frame=" << id << " text=[" << line << "]\n" << std::flush;
                }
            }
        }
        if (resumed || m_pScripts->GetMissionRequests(44))
        {
            const bool campaign = CFileMgr::HasArgument(" -stories-campaign-test");
            if (!b.m_CutsceneMgr.m_bPlaying)
                m_nCutsceneSkips = 0;
            if ((!m_bObserveShots || m_bSkipMotionCapture) && b.m_CutsceneMgr.m_bPlaying &&
                b.m_CutsceneMgr.m_nIndex >= 180 && !m_nCutsceneSkips++)
            {
                VcsSnapshot(440002);
                b.SkipCutscene();
            }
            const auto now = m_pScripts->m_VM.m_nClock;
            if (b.m_CutsceneMgr.m_bPlaying || now < m_nNextTravel)
                return;
            if (*reinterpret_cast<unsigned short*>(sa::addr::ControlsDisabled) || b.m_bHudHidden)
            {
                // Scripted shops can wait for controller input while movement is disabled.
                if (campaign)
                    CampaignInput(now);
                return;
            }
            if (m_Captures.contains(44003))
            {
                if (m_Captures.insert(44004).second)
                    m_nReportAt = now + 1800;
                if (now >= m_nReportAt && m_Captures.insert(44005).second)
                    VcsSnapshot(440005);
            }
            const auto actor = b.m_Player.m_nActor;
            if (!resumed && m_Captures.insert(44006).second)
            {
                // Exercise both original forms against a live actor without
                // diverting mission execution or changing the live SCM globals.
                auto scratch = std::make_unique<scm::CScriptVM>(m_pScripts->m_VM.m_Image);
                scratch->m_aScriptSpace[5013] = actor;
                auto& t = scratch->StartNewScript(0x37dee);
                t.m_aLocalVars[24] = actor;
                auto& flags = b.m_Peds.m_State[actor].pedFlags[1];
                const auto original = flags;
                constexpr uint64_t mask = (1ull << 26) | (1ull << 54);
                auto apply = [&](u32 pc, bool on)
                {
                    t.m_nCurrentIP = pc;
                    auto command = scratch->ReadCommand(t);
                    Require(command.op == COMMAND_SET_CHAR_FRIGHTENED_IN_JACKED_CAR &&
                                command.args.at(0).AsInt() == actor && command.args.at(1).AsInt() == int(on) &&
                                b.ProcessScriptCommand(t, command), "0368 dispatch");
                    Require(flags == (on ? original | mask : original & ~mask), "0368 changed unrelated flags");
                };
                apply(0x37dee, true);
                apply(0xc08db, false);
                flags = original;
                m_Output << "SCM_TEST 0368 actor=" << actor << " set=1 clear=1 adjacent=preserved\n" << std::flush;
            }
            if (campaign && !m_bHoldContacts && now >= m_nNextContact && !m_Contact && !m_bEnterTestVehicle &&
                b.m_nMissionFlag >= 0 && !m_pScripts->m_VM.m_aScriptSpace.at(b.m_nMissionFlag).AsInt() &&
                !b.m_nArea && b.m_bHandedOff)
            {
                const auto player = b.GetPosition(actor);
                float nearest = 1.e6f;
                for (auto& [handle, point] : m_TestContacts)
                    if (b.m_Markers.HasBlip(handle) && (point - player).GetLength() < nearest)
                    {
                        m_Contact = point;
                        nearest = (point - player).GetLength();
                    }
                if (m_Contact)
                {
                    m_nNextContact = now + 12000;
                    m_nTestVehicle = -1;
                }
            }
            if (campaign)
            {
                CampaignInput(now);
                if (!m_bHoldContacts && !m_Contact && !m_bEnterTestVehicle && m_TestTargets.empty())
                    for (auto [blip, ped] : m_TestFriends)
                        if (!m_HiddenTestBlips.contains(blip) && b.m_Markers.HasBlip(blip) && b.IsPedValid(ped))
                        {
                            auto point = b.GetPosition(ped);
                            if ((point - b.GetPosition(actor)).GetLength() > 6.f)
                            {
                                m_Contact = point + CVector{2.f, 0.f, 0.f};
                                m_Output << "TEST approach friend " << ped << "\n";
                            }
                            break;
                        }
            }
            if (campaign && b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor))
            {
                auto& engine = b.m_ScriptEngine;
                engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, actor, sa::tScriptOutput{0});
                m_nTestVehicle = engine.GetResult();
                m_bEnterTestVehicle = false;
                if (m_bTestHose && b.IsVehicleValid(m_nTestVehicle))
                {
                    engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, m_nTestVehicle, sa::tScriptOutput{0});
                    if (engine.GetResult() == actor)
                        AimWaterCannon(b, m_nTestVehicle, now, m_nNextHoseReport, m_Output);
                }
                // A scripted driver owns the route. Never leave the seat or
                // move the car to approach a pedestrian or a marker in this role.
                if (!b.IsVehicleValid(m_nTestVehicle))
                    return;
                engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, m_nTestVehicle, sa::tScriptOutput{0});
                const int driver = engine.GetResult();
                if (driver == actor && m_TestHover)
                    TestHover();
                if (driver == actor && m_bTestAirFire)
                    TestAircraftGuns(now);
                if (driver != actor)
                {
                    if (!m_bTestCombat || !b.IsPedValid(driver))
                        return;
                    const auto origin = b.GetPosition(m_nTestVehicle, true);
                    int target = -1;
                    float nearest = 55.f;
                    for (auto [blip, ped] : m_TestTargets)
                    {
                        if (ped == driver || ped == actor || m_HiddenTestBlips.contains(blip) ||
                            !b.m_Markers.HasBlip(blip) || !b.IsPedValid(ped) ||
                            engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) ||
                            engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, m_nTestVehicle))
                            continue;
                        const float range = (b.GetPosition(ped) - origin).GetLength();
                        if (range < nearest)
                        {
                            target = ped;
                            nearest = range;
                        }
                    }
                    if (target != -1 && !*reinterpret_cast<bool*>(sa::addr::MenuActive))
                    {
                        if (m_nLastTarget != target || now >= m_nNextAction)
                            engine.ExecuteCommand(sa::COMMAND_TASK_DRIVE_BY, actor, target, -1, 0.f, 0.f, 0.f, 55.f, 8, 1, 100);
                        const auto at = b.GetPosition(target);
                        engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEADING, m_nTestVehicle, sa::tScriptOutput{0});
                        const float angle = engine.GetFloatResult(0) * .01745329252f;
                        CVector side{std::cos(angle), std::sin(angle), 0.f};
                        const auto offset = at - origin;
                        if (offset.x * side.x + offset.y * side.y < 0.f)
                            side = side * -1.f;
                        // CWeapon can report zero delay outside the animation
                        // task. Limit trigger samples independently of frame rate.
                        if (now >= m_nPassengerShot && nearest < 42.f)
                        {
                            FireTestWeapon(actor, target, origin, at, side, true);
                            m_nPassengerShot = now + 70;
                        }
                    }
                    m_nLastTarget = target;
                    if (now < m_nNextAction)
                        return;
                    engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, m_nTestVehicle, sa::tScriptOutput{0});
                    m_Output << "TEST passenger car=" << m_nTestVehicle << " driver=" << driver
                             << " hp=" << engine.GetResult() << " target=" << target << " pos=" << origin.x << ","
                             << origin.y << "," << origin.z;
                    engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, actor, sa::tScriptOutput{0});
                    m_Output << " player=" << engine.GetResult();
                    engine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, actor, sa::tScriptOutput{0});
                    const int weapon = engine.GetResult();
                    engine.ExecuteCommand(sa::COMMAND_GET_AMMO_IN_CHAR_WEAPON, actor, weapon, sa::tScriptOutput{0});
                    m_Output << " weapon=" << weapon << " ammo=" << engine.GetResult();
                    if (auto car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(m_nTestVehicle))
                    {
                        m_Output << " job=" << int(car[sa::addr::VehicleCarMission])
                                 << " action=" << int(car[sa::addr::VehicleTempAction]);
                        if (auto damage = *reinterpret_cast<u8**>(car + sa::addr::PhysicalDamageEntity))
                            m_Output << " impact=" << int(damage[sa::addr::EntityTypeOffset] & 7) << "/"
                                     << *reinterpret_cast<uint16_t*>(damage + sa::addr::EntityModelOffset)
                                     << "/" << *reinterpret_cast<float*>(car + sa::addr::PhysicalDamageIntensity);
                        auto hits = reinterpret_cast<u8**>(car + sa::addr::CollidedEntitiesOffset);
                        for (int i = 0; i < std::min<int>(car[sa::addr::NumCollidedOffset], 6); ++i)
                            if (auto hit = hits[i])
                                m_Output << " contact=" << int(hit[sa::addr::EntityTypeOffset] & 7) << "/"
                                         << *reinterpret_cast<uint16_t*>(hit + sa::addr::EntityModelOffset);
                    }
                    if (auto it = b.m_Vehicles.m_Routes.find(m_nTestVehicle); it != b.m_Vehicles.m_Routes.end())
                    {
                        const auto& route = it->second;
                        auto sight = reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, void*, u8**,
                            bool, bool, bool, bool, bool, bool, bool, bool)>(sa::addr::ProcessLineOfSight);
                        auto& ignore = *reinterpret_cast<u8**>(sa::addr::WorldIgnoreEntity);
                        auto old = ignore;
                        ignore = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(m_nTestVehicle);
                        auto axis = route.to - origin;
                        axis.z = 0.f;
                        axis = axis * (1.f / std::max(.01f, axis.GetLength()));
                        for (float side : {0.f, -1.f, 1.f})
                        {
                            CVector start = origin + CVector{axis.y * side, -axis.x * side, 0.f};
                            alignas(16) u8 point[48]{};
                            u8* hit = nullptr;
                            if (sight(start, start + axis * 25.f, point, &hit, true, true, false, true, true,
                                      false, false, false) && hit)
                                m_Output << " ahead=" << side << "/" << int(hit[sa::addr::EntityTypeOffset] & 7)
                                         << "/" << *reinterpret_cast<uint16_t*>(hit + sa::addr::EntityModelOffset)
                                         << "/" << (*reinterpret_cast<CVector*>(point) - start).GetLength();
                        }
                        ignore = old;
                        m_Output << " moving=" << route.moving << " speed=" << route.speed << "/" << route.cruise
                                 << " cruise=" << route.cruising << " accurate=" << route.accurate
                                 << " dest=" << route.to.x << "," << route.to.y;
                    }
                    m_Output << "\n" << std::flush;
                    m_nNextAction = now + 1200;
                    return;
                }
            }
            std::optional<CVector> pickup;
            // For distant markers an escort cannot keep up with on-foot test travel.
            // Board a real nearby car and let the follower's own SA task handle entry.
            if (campaign && m_bTestMarkers && m_Contact && !m_bEnterTestVehicle && !b.m_nArea &&
                (*m_Contact - b.GetPosition(actor)).GetLength() > 80.f)
            {
                auto& engine = b.m_ScriptEngine;
                const bool driving = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor);
                int waiting = 0;
                for (const auto& [ped, state] : b.m_Peds.m_State)
                    if (state.leader == actor && b.IsPedValid(ped) && !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) &&
                        (!driving || !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, m_nTestVehicle)))
                        ++waiting;
                if (waiting && driving)
                    return;
                if (waiting)
                {
                    const auto here = b.GetPosition(actor);
                    m_nTestVehicle = FindEscortVehicle(b, here, waiting);
                    if (m_nTestVehicle < 0)
                        return;
                    // Collect the real car and drive it back to the pickup.
                    // Never warp a passenger or mark a seat occupied ourselves.
                    if ((b.GetPosition(m_nTestVehicle, true) - here).GetLength() > 16.f)
                        pickup = here + CVector{4.f, 0.f, 0.f};
                    m_bEnterTestVehicle = true;
                    m_Output << "TEST escort vehicle=" << m_nTestVehicle << " waiting=" << waiting << "\n";
                }
            }
            if (!m_Contact && !m_bEnterTestVehicle && TestCombat(now))
                return;
            if (m_bEnterTestVehicle &&
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, m_nTestVehicle))
            {
                m_Output << "TEST enter marked car " << m_nTestVehicle << "\n" << std::flush;
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, actor, m_nTestVehicle);
                if (pickup && b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, actor, m_nTestVehicle))
                    b.PlaceVehicle(m_nTestVehicle, *pickup);
                m_bEnterTestVehicle = false;
                m_nNextTravel = now + 3000;
            }
            else if (m_Contact)
            {
                auto p = *m_Contact;
                m_Contact.reset();
                const bool driving = b.IsVehicleValid(m_nTestVehicle) &&
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, actor, m_nTestVehicle);
                m_Output << "TEST approach mission marker " << p.x << "," << p.y << "," << p.z
                         << " driving=" << driving << "\n" << std::flush;
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, p.x, p.y);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, p.x, p.y, p.z);
                if (driving)
                    b.PlaceVehicle(m_nTestVehicle, p);
                else
                    b.PlacePed(actor, p, false);
                m_nNextTravel = now + 2000;
            }
            return;
        }
        auto& g = m_pScripts->m_VM.m_aScriptSpace;
        auto now = m_pScripts->m_VM.m_nClock;
        if (m_nPhase != g[5368].AsInt())
        {
            m_nPhase = g[5368].AsInt();
            m_nEntered = now;
            m_Output << "PHASE " << m_nPhase << " ms=" << now << " control=" << b.m_bHandedOff << "\n"
                     << std::flush;
        }
        auto elapsed = now - m_nEntered;
        auto once = [&](unsigned id) { return m_Captures.insert(id).second; };
        auto snap = [&](unsigned id)
        {
            if (once(id))
                VcsSnapshot(id);
        };
        if (now >= m_nReportAt && b.m_Player.m_bSpawned)
        {
            m_nReportAt = now + 1500;
            auto p = b.GetPosition(b.m_Player.m_nActor);
            m_Output << "CHECK " << now << " phase=" << m_nPhase << " player=" << p.x << "," << p.y << "," << p.z
                     << " control=" << b.m_bHandedOff << " current=" << g[2513].AsInt();
            for (int idx : {5403, 5615, 5394, 5448, 5468})
                if (b.IsVehicleValid(g[idx].AsInt()))
                {
                    auto v = b.GetPosition(g[idx].AsInt(), true);
                    m_Output << " $" << idx << "=" << v.x << "," << v.y << "," << v.z;
                }
            m_Output << "\n" << std::flush;
        }
        if (!m_bRequestedSkip && now >= 2700)
        {
            ProcessKey(VK_BACK);
            m_bRequestedSkip = true;
        }
        if (m_nPhase == 10 && now >= 2200)
            snap(410010);
        int bike = g[5403].AsInt();
        if (m_nPhase == 15 && b.m_bHandedOff && b.IsVehicleValid(bike))
        {
            if (elapsed >= 900)
                snap(410015);
            if (elapsed >= 1800 && once(15))
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, b.m_Player.m_nActor, bike);
        }
        if (m_nPhase == 20 && b.IsVehicleValid(bike))
        {
            if (elapsed >= 1400)
                snap(410020);
            if (elapsed >= 2000 && once(200))
            {
                CVector target{g[5374].AsFloat(), g[5378].AsFloat(), g[5382].AsFloat()};
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, target.x, target.y);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, target.x, target.y, target.z);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES, bike, target.x, target.y + 14.f,
                                                target.z);
                b.m_Camera.Aim(b.m_ScriptEngine, {target + CVector{5.f, 16.f, 4.f}, target});
            }
            if (elapsed >= 3100 && once(201))
            {
                TraceMarkers(m_Output, m_nPhase, g[5373].AsInt());
                snap(410021);
            }
            if (elapsed >= 3800 && once(20))
            {
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                float x = g[5374].AsFloat(), y = g[5378].AsFloat(), z = g[5382].AsFloat();
                m_Output << "TEST airport " << x << "," << y << "," << z << "\n" << std::flush;
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, x, y);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, x, y, z);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES, bike, x, y, z);
            }
        }
        if ((m_nPhase == 15 || m_nPhase == 30 || m_nPhase == 60 || m_nPhase == 70 || m_nPhase == 80 ||
             m_nPhase == 88 || m_nPhase == 999) &&
            // The entry arrow is frustum culled until the camera faces the door at phase 88.
            elapsed >= (m_nPhase == 88 ? 2650 : 1300) && once(3000 + m_nPhase))
            TraceMarkers(m_Output, m_nPhase, g[5386].AsInt());
        if (m_nPhase == 70 || m_nPhase == 80 || m_nPhase == 88)
        {
            if (elapsed >= 1900 && once(4000 + m_nPhase))
            {
                const int n = m_nPhase == 70 ? 5375 : m_nPhase == 80 ? 5376 : 5377;
                const CVector target{g[n].AsFloat(), g[n + 4].AsFloat(), g[n + 8].AsFloat()};
                const auto offset = m_nPhase == 70   ? CVector{-7.f, -5.f, 3.f}
                                    : m_nPhase == 80 ? CVector{-20.f, 0.f, 7.f}
                                                     : CVector{-6.f, 4.f, 1.6f};
                b.m_Camera.Aim(b.m_ScriptEngine, {target + offset, target});
            }
            if (elapsed >= 2700)
                snap(411000 + m_nPhase);
            if (elapsed >= 3100 && once(5000 + m_nPhase))
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
        }
        swimTest = b.m_bHandedOff && m_nPhase == 60 && elapsed > 1500 && elapsed < 8500;
        if (swimTest && once(60))
        {
            m_Output << "TEST swim toward objective\n" << std::flush;
        }
        // Test-only travel shortcut. Never alter the VM, IF result, timer, or instruction pointer.
        if (b.m_bHandedOff && elapsed > 3500 &&
            (m_nPhase == 60 || m_nPhase == 70 || m_nPhase == 80 || m_nPhase == 88) &&
            (m_nPhase != 60 || elapsed > 9000) && once(1000 + m_nPhase))
        {
            int n = m_nPhase <= 70 ? 5375 : m_nPhase == 80 ? 5376 : 5377;
            float x = g[n].AsFloat(), y = g[n + 4].AsFloat(), z = g[n + 8].AsFloat();
            // Leave the water outside the gate, then enter at the actual radar point.
            if (m_nPhase == 60)
                y += 10.f;
            m_Output << "TEST travel " << x << "," << y << "," << z << "\n" << std::flush;
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, b.m_Player.m_nActor);
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, x, y);
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, x, y, z);
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES, b.m_Player.m_nActor, x, y, z);
        }
        if (m_nPhase == 999)
        {
            if (CGenericGameStorage::Probe(" -stories-save-store"))
            {
                if (elapsed > 4500 && once(59991))
                {
                    b.Ground(b.GetPosition(b.m_Player.m_nActor), "after-pass");
                    for (auto& [id, point] : b.m_SavePickups)
                        if (b.m_nArea == point.area)
                        {
                            auto at = point.at;
                            m_Output << "SAVE TEST approaching id=" << id << "\n" << std::flush;
                            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES, b.m_Player.m_nActor,
                                                            at.x - 2.5f, at.y, at.z - 1.f);
                            break;
                        }
                }
                if (elapsed > 5500 && once(59992))
                    snap(650010);
                if (elapsed > 6500 && once(59993))
                    for (auto& [id, point] : b.m_SavePickups)
                        if (b.m_nArea == point.area)
                        {
                            auto at = point.at;
                            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES, b.m_Player.m_nActor,
                                                            at.x, at.y, at.z - 1.f);
                            break;
                        }
                return;
            }
            if (elapsed > 500)
                snap(419999);
            if (elapsed > 4200 && once(4999))
            {
                b.Ground(b.GetPosition(b.m_Player.m_nActor), "after-pass");
                snap(419998);
            }
            if (elapsed > 6000 && b.m_nArea && once(5999))
            {
                auto p = b.GetPosition(b.m_Player.m_nActor);
                for (const auto& gate : b.m_EntryExitMgr.m_Gates)
                    if (gate.from == b.m_nArea && (gate.entry - p).GetLength() < 40.f)
                    {
                        m_Output << "TEST exit through " << gate.name << "\n" << std::flush;
                        b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES, b.m_Player.m_nActor,
                                                        gate.entry.x, gate.entry.y, gate.entry.z);
                        break;
                    }
            }
            if (elapsed > 10000 && once(6999))
            {
                b.Ground(b.GetPosition(b.m_Player.m_nActor), "after-exit");
                TraceMarkers(m_Output, m_nPhase, g[5386].AsInt());
                snap(419997);
            }
            if (elapsed > 10600 && once(7001))
                snap(419996);
            if (elapsed > 14300 && once(7003))
                snap(419993);
            if (elapsed > 11200 && once(7002))
            {
                snap(419995);
                m_Output << "TEST radar hidden hud=" << b.m_bHudHidden << " radar=" << b.m_bRadarHidden
                         << " interior=" << b.m_bInteriorRadarHidden << "\n" << std::flush;
                if (CFileMgr::HasArgument(" -stories-map-test"))
                {
                    host::setup::mapProbe = 1;
                    host::setup::menu[0x33] = 1;
                }
            }
            // During free roam, visit the closest SCM-created street pickup for
            // the pistol. Only the native pickup system can supply ammunition.
            const bool campaign = CFileMgr::HasArgument(" -stories-campaign-test");
            if (elapsed > 11500 && !b.m_nArea && m_Contact && !m_TestAmmoPickups.empty() &&
                (once(7998) || (campaign && elapsed > 13600 && once(7997))))
            {
                auto pos = b.GetPosition(b.m_Player.m_nActor);
                float nearest = std::numeric_limits<float>::max();
                std::optional<CVector> pickup;
                int pickupId = -1;
                for (auto [id, point] : m_TestAmmoPickups)
                {
                    float distance = (point - pos).GetLength();
                    if (b.m_StreetPickups.contains(id) && distance < nearest)
                    {
                        nearest = distance;
                        pickupId = id;
                        pickup = point;
                    }
                }
                if (pickup)
                {
                    auto p = *pickup;
                    m_TestAmmoPickups.erase(pickupId);
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, p.x, p.y);
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, p.x, p.y, p.z);
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES_NO_OFFSET, b.m_Player.m_nActor,
                                                      p.x, p.y, p.z);
                    m_Output << "TEST approach SCM pickup " << p.x << "," << p.y << "," << p.z << "\n" << std::flush;
                }
            }
            if (elapsed > (campaign ? 15700 : 13600) && !b.m_nArea && m_Contact && once(7999))
            {
                auto p = *m_Contact;
                m_Contact.reset();
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_AMMO_IN_CHAR_WEAPON, b.m_Player.m_nActor, 22,
                                                sa::tScriptOutput{0});
                m_Output << "TEST inventory before contact ammo=" << b.m_ScriptEngine.GetResult() << "\n";
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, p.x, p.y);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, p.x, p.y, p.z);
                m_Output << "TEST approach SCM contact " << p.x << "," << p.y << "," << p.z << "\n" << std::flush;
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES, b.m_Player.m_nActor, p.x, p.y, p.z);
            }
        }
        if (m_nPhase >= 30 && m_nPhase <= 90 && elapsed < 80000 && elapsed % 3000 >= 1500)
            snap(410000 + m_nPhase * 100 + unsigned(elapsed / 3000));
    }
} // namespace stories

namespace stories
{
    void CGame::CampaignInputLiberty()
    {
        TraceHudFrame(m_Output, m_nPhase);
        const auto now = m_pScripts->m_VM.m_nClock;
        // Apply input after SA polls the pads so a new press has an unpressed previous frame.
        if (now < m_nPhaseAt)
            return;
        m_nPhaseAt = now + (m_bTestLibertyCamera ? 100 : m_nTestOpponent >= 0 ? 175 : 500);
        // The resident shops read GUI input while movement is locked.
        const auto button = fs::path(CFileMgr::Build) / "lcs-button.txt";
        std::ifstream buttonInput(button);
        int index, duration;
        if (buttonInput >> index >> duration && index >= 4 && unsigned(index) < m_TestButtonsUntil.size() &&
            duration > 0 && duration <= 5000)
        {
            buttonInput.close();
            std::error_code error;
            if (fs::remove(button, error))
            {
                m_TestButtonsUntil[index] = now + duration;
                m_Output << "ASSIST pad " << index << " duration=" << duration << std::endl;
            }
        }
        auto& world = *m_pWorld;
        if (m_bTestLibertyCamera)
        {
            if (world.m_bHandedOff && world.IsPedValid(world.m_Player.m_nActor) &&
                world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, world.m_Player.m_nActor))
            {
                using namespace sa::addr;
                auto& engine = world.m_ScriptEngine;
                engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, world.m_Player.m_nActor,
                                      sa::tScriptOutput{0});
                const int handle = engine.GetResult();
                const auto car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
                if (car && *reinterpret_cast<int*>(car + VehicleSubType) == 0)
                {
                    const int model = *reinterpret_cast<uint16_t*>(car + EntityModelOffset);
                    // CAutomobile uses LF, LB, RF, RB order for its contact array.
                    constexpr int nodes[] = {5, 7, 2, 4};
                    for (unsigned i = 0; i < 4; ++i)
                    {
                        if (reinterpret_cast<float*>(car + PreviousWheelCompression)[i] >= 1.f)
                            continue;
                        const auto point = car + AutomobileContacts + i * ContactSize;
                        const auto normal = *reinterpret_cast<CVector*>(point + ContactNormal);
                        if (std::abs(normal.GetLength() - 1.f) > .01f)
                            continue;
                        CVector center{};
                        using Position = void(__thiscall*)(void*, int, CVector&);
                        reinterpret_cast<Position>(AutomobileComponentPosition)(car, nodes[i], center);
                        const auto delta = center - *reinterpret_cast<CVector*>(point);
                        const float distance = normal.x * delta.x + normal.y * delta.y + normal.z * delta.z;
                        const float radius = reinterpret_cast<float*>(car + AutomobileLineLength)[i] -
                                             reinterpret_cast<float*>(car + AutomobileSpringLength)[i];
                        m_Output << "WHEEL ms=" << now << " model=" << model << " wheel=" << i
                                 << " surface=" << unsigned(point[ContactSurfaceB])
                                 << " radius=" << radius << " clearance=" << distance - radius << "\n";
                    }
                }
            }
            // Sample after the engine has processed the requested camera. Do not
            // use automatic mission travel while checking player and vehicle follow.
            const auto request = fs::path(CFileMgr::Build) / "lcs-camera.txt";
            std::ifstream input(request);
            unsigned frame;
            if (input >> frame && frame < 100)
            {
                std::string action;
                input >> action;
                tCameraShot shot{};
                if (action == "aim")
                {
                    for (auto* point : {&shot.eye, &shot.aim})
                        if (!(input >> point->x >> point->y >> point->z) || !std::isfinite(point->GetLength()) ||
                            point->GetLength() > 5000.f)
                            return;
                }
                input.close();
                std::error_code error;
                const auto cam = *reinterpret_cast<const u8*>(sa::addr::ActiveCam);
                if (cam < 3 && fs::remove(request, error))
                {
                    const auto mode =
                        *reinterpret_cast<const uint16_t*>(sa::addr::CameraMode + cam * sa::addr::CamSize);
                    m_Output << "CAMERA frame=" << frame << " mode=" << mode
                             << " pan=" << world.m_Camera.m_nDuration
                             << " pending=" << world.m_Camera.m_bPendingPan << " ms=" << now
                             << " fade=" << int(*reinterpret_cast<const u8*>(sa::addr::DrawFadeValue))
                             << " playing=" << world.m_CutsceneMgr.m_bPlaying << std::endl;
                    if (action == "aim")
                    {
                        world.m_Camera.Aim(world.m_ScriptEngine, shot);
                        return;
                    }
                    if (action == "restore")
                    {
                        world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                        return;
                    }
                    using namespace sa::addr;
                    int outside = 0, nearby = 0;
                    const auto player = world.GetPosition(world.m_Player.m_nActor);
                    if (const auto pool = *reinterpret_cast<u8**>(PedPool))
                    {
                        const auto flags = *reinterpret_cast<const u8**>(pool + PoolFlags);
                        for (int i = 0; i < *reinterpret_cast<const int*>(pool + PoolCapacity); ++i)
                        {
                            const int handle = (i << 8) | flags[i];
                            if ((flags[i] & 128) || handle == world.m_Player.m_nActor)
                                continue;
                            const auto ped = reinterpret_cast<const u8*(__cdecl*)(int)>(GetPed)(handle);
                            if (!ped || ped[EntityAreaOffset] != 0)
                                continue;
                            ++outside;
                            const auto p = world.GetPosition(handle);
                            if ((player - p).GetLength() < 60.f)
                            {
                                ++nearby;
                                m_Output << "EXTERIOR ped=" << handle << " xyz=" << p.x << "," << p.y << "," << p.z
                                         << " rw=" << bool(*reinterpret_cast<void* const*>(ped + EntityRwObject)) << "\n";
                            }
                        }
                    }
                    m_Output << "INTERIOR frame=" << frame << " room=" << world.m_nArea
                             << " host=" << *reinterpret_cast<const int*>(CurrentArea)
                             << " visible=" << *reinterpret_cast<const int*>(VisibleEntityCount)
                             << " outsidePeds=" << outside << " nearby=" << nearby << std::endl;
                    VcsSnapshot(672100 + frame);
                    if (action == "skip")
                        ProcessKey(VK_SPACE);
                }
            }
        }
        if (!world.m_bHandedOff || world.m_CutsceneMgr.m_bPlaying || world.m_bSavePending)
            return;
        if (now >= m_nNextLibertyInput && m_nNextLibertyInput != 0 && now - m_nNextLibertyInput < 500)
        {
            const auto here = world.GetPosition(world.m_Player.m_nActor);
            for (const auto& [handle, owner] : world.m_Pickups.Entries())
                if (const auto* pickup = sa::tPickup::Resolve(handle))
                {
                    CVector point{pickup->x / 8.f, pickup->y / 8.f, pickup->z / 8.f};
                    if ((here - point).GetLength() <= 4.f)
                        m_Output << "TEST nearby pickup=" << handle << " model=" << pickup->model
                                 << " object=" << bool(pickup->object) << " type=" << int(pickup->type)
                                 << " flags=" << int(pickup->flags) << " ammo=" << pickup->ammo << std::endl;
                }
        }
        const auto vehicle = fs::path(CFileMgr::Build) / "lcs-vehicle.txt";
        std::ifstream vehicleInput(vehicle);
        int selected;
        if (vehicleInput >> selected)
        {
            vehicleInput.close();
            std::error_code error;
            if (fs::remove(vehicle, error))
            {
                auto& engine = world.m_ScriptEngine;
                const int actor = world.m_Player.m_nActor;
                const bool seated = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor);
                if (seated && selected == -1)
                    engine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_ANY_CAR, actor);
                else if (!seated && world.IsVehicleValid(selected) &&
                         !engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, selected))
                    engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, actor, selected);
                else
                    return;
                m_Output << "ASSIST vehicle request " << selected << std::endl;
                m_nNextLibertyInput = now + 2400;
            }
        }
        // Explicit combat requests select a live opponent. Use the existing SA test
        // driver with the player's actual inventory and the engine's hit detection.
        const auto opponent = fs::path(CFileMgr::Build) / "lcs-opponent.txt";
        std::ifstream selection(opponent);
        int target;
        if (selection >> target)
        {
            selection.close();
            std::error_code error;
            if (fs::remove(opponent, error))
            {
                m_nTestOpponent = world.IsPedValid(target) && target != world.m_Player.m_nActor ? target : -1;
                m_Output << "ASSIST selected opponent " << m_nTestOpponent << std::endl;
            }
        }
        if (m_nTestOpponent >= 0 &&
            world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_PLAYER_CONTROL_ON, world.m_Player.m_nPlayer))
            TestCombat(now);
        // One-shot sandbox travel requests for manual testing of unlocked contacts and interiors.
        const auto path = fs::path(CFileMgr::Build) / "lcs-travel.txt";
        std::ifstream input(path);
        CVector at;
        if (!(input >> at.x >> at.y >> at.z) || !std::isfinite(at.x) || !std::isfinite(at.y) ||
            !std::isfinite(at.z) || std::abs(at.x) > 3000 || std::abs(at.y) > 3000 || std::abs(at.z) > 1000)
            return;
        float angle = 0.f;
        const bool turn = bool(input >> angle) && std::isfinite(angle);
        input.close();
        std::error_code error;
        if (!fs::remove(path, error))
            return;
        world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, at.x, at.y);
        world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, at.x, at.y, at.z);
        const int player = world.m_Player.m_nActor;
        if (world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, player))
        {
            auto& engine = world.m_ScriptEngine;
            engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, player, sa::tScriptOutput{0});
            const int car = engine.GetResult();
            if (car > 0 && engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, car))
            {
                engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, car, sa::tScriptOutput{0});
                if (engine.GetResult() == player)
                {
                    engine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES, car, at.x, at.y, at.z);
                    if (turn)
                        engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, car, angle);
                    engine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, car, 0.f);
                    m_Output << "ASSIST vehicle travel " << car << " to " << at.x << "," << at.y << "," << at.z
                             << std::endl;
                    m_nNextLibertyInput = now + 2000;
                    return;
                }
            }
        }
        const auto start = world.GetPosition(player);
        // Move nearby on-foot followers with the test player, preserving their actual formation.
        for (const auto& [ped, state] : world.m_Peds.m_State)
            if (state.leader == player && world.IsPedValid(ped) &&
                !world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
            {
                const auto offset = world.GetPosition(ped) - start;
                if (offset.GetLength() <= 8.f)
                {
                    world.PlacePed(ped, at + offset);
                    m_Output << "ASSIST follower travel " << ped << std::endl;
                }
            }
        world.PlacePed(player, at, true);
        m_Output << "ASSIST requested travel " << at.x << "," << at.y << "," << at.z << std::endl;
        m_nNextLibertyInput = now + 2000;
    }

    // Opt-in travel assistance only. Leave the observed predicate, script state and objectives alone.
    void CGame::TestLiberty(const scm::CRunningScript& thread, const scm::tScriptCommand& command)
    {
        using enum scm::eOperation;
        auto& world = *m_pWorld;
        const auto now = m_pScripts->m_VM.m_nClock;
        auto& engine = world.m_ScriptEngine;
        if (command.operation == AddBlipForCar)
            m_TestFriends[command.args[1].ptr->AsInt()] = command.args[0].AsInt();
        if (command.operation == RemoveBlip)
            m_TestFriends.erase(command.args[0].AsInt());
        if (command.operation == RegisterMissionPassed)
            m_Captures.insert(650311);
        if (command.operation == MissionHasFinished)
        {
            m_TestFriends.clear();
            m_nTestOpponent = -1;
        }
        if (now < m_nNextLibertyInput || !world.m_bHandedOff || world.m_CutsceneMgr.m_bPlaying ||
            !engine.ExecuteCommand(sa::COMMAND_IS_PLAYER_CONTROL_ON, world.m_Player.m_nPlayer))
            return;
        const auto& args = command.args;
        const int ped = world.m_Player.m_nActor;
        if (command.operation == IsPlayerInCar)
        {
            const int car = args[1].AsInt();
            const bool marked = std::any_of(m_TestFriends.begin(), m_TestFriends.end(), [&](const auto& pair)
                                            { return pair.second == car && world.m_Markers.HasBlip(pair.first); });
            if (!marked || !world.IsVehicleValid(car) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
                return;
            engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, ped, car);
        }
        else if (command.operation == HasPickupBeenCollected)
        {
            // Approach a live, nearby mission pickup. Only SA can issue the collection event.
            const int handle = args[0].AsInt();
            const auto* pickup = sa::tPickup::Resolve(handle);
            if (!pickup || world.m_SavePickups.contains(handle) || pickup->type != 3 ||
                engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
                return;
            CVector at{pickup->x / 8.f, pickup->y / 8.f, pickup->z / 8.f};
            if ((world.GetPosition(ped) - at).GetLength() > 15.f)
                return;
            world.PlacePed(ped, {at.x, at.y, at.z - .8f});
        }
        else if (command.operation == LocatePlayerInCar3D || command.operation == LocatePlayerOnFoot3D)
        {
            if (command.neg || thread.m_bCondition)
                return;
            const CVector at{args[1].AsFloat(), args[2].AsFloat(), args[3].AsFloat()};
            const bool driving = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped);
            if (driving != (command.operation == LocatePlayerInCar3D))
                return;
            engine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, at.x, at.y);
            engine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, at.x, at.y, at.z);
            if (driving)
            {
                engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, ped, sa::tScriptOutput{0});
                const int car = engine.GetResult();
                if (!world.IsVehicleValid(car))
                    return;
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES, car, at.x, at.y, at.z);
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, car, 0.f);
            }
            else
                world.PlacePed(ped, at);
        }
        else
            return;
        m_Output << "ASSIST travel " << Describe(thread, command) << std::endl;
        m_nNextLibertyInput = now + 2400;
    }
} // namespace stories
