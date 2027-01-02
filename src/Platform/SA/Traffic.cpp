#include "Platform/SA/Traffic.h"
#include "Core/GameResources.h"
#include "Installer/TrafficConverter.h"
#include "Platform/SA/ScriptEngine.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Platform/SALF/Offsets.h"
#include "Streaming/ModelInfo.h"
#include "Streaming/Streaming.h"

namespace stories::sa
{
    namespace
    {
        using namespace addr;
        uintptr_t previousCycle = 0, previousPedPick = 0;
        constexpr uintptr_t RotatePedCall = 0x40A6E8, PickPedModel = 0x60FFD0;
        constexpr uintptr_t PedCount = 0x8E4BB0;
        uintptr_t PedTableOperand()
        {
            return host::Matches(0x40BDA0, "\xe9\x3b\x46\x16\x01") ? 0x15703E7 : StreamedPedTableOperand;
        }
        constexpr unsigned ModelRefCount = 8;
        // ChooseCivilianOccupationForVehicle reads CVehicleModelInfo::m_nVehicleClass as int8.
        constexpr unsigned VehicleModelClass = 0x4D;
        using tNode = CPathNetwork::tNode;
        using tNavigation = CPathNetwork::tNavigation;

        struct tPaths
        {
            u8 prefix[0x804];
            tNode* nodes[72];
            tNavigation* navigation[72];
            void* links[72];
            void* lengths[72];
            void* crossings[72];
            void* indices[64];
            void* temp[64];
            u32 counts[5][72];
        };
        static_assert(offsetof(tPaths, counts) == 0xfa4 && offsetof(tPaths, indices) == 0xda4);
        template <class T> T& At(uintptr_t address)
        {
            return *reinterpret_cast<T*>(address);
        }

        // The host rebases the DAT model range in the scene loader. Its ordinary
        // unconditional request would replace the resident graph with empty DATs.
        void __cdecl RequestScenePath(int model, int flags)
        {
            const unsigned area = unsigned(model) - host::FirstPathModel();
            if (area < 64 && At<tPaths>(ThePaths).nodes[area])
                return;
            reinterpret_cast<void(__cdecl*)(int, int)>(RequestModel)(model, flags);
        }

        int __cdecl PickReplacementPed()
        {
            // SALF can extend the scan beyond SA's eight-slot eviction limit.
            // At that limit SA assumes the candidate is occupied and dereferences
            // its model to release the TXD. A free slot (-1) is not an eviction.
            constexpr int limit = 8;
            if (At<int>(PedCount) == limit)
            {
                const int* slots;
                std::memcpy(&slots, reinterpret_cast<const void*>(PedTableOperand()), sizeof(slots));
                for (int i = 0; i < limit; ++i)
                {
                    const auto info = slots[i] < 0 ? nullptr : host::ModelInfo(slots[i]);
                    if (!info)
                        return -1;
                    if (!*reinterpret_cast<const uint16_t*>(info + ModelRefCount))
                        return reinterpret_cast<int(__cdecl*)()>(previousPedPick)();
                }
                return -1;
            }
            return reinterpret_cast<int(__cdecl*)()>(previousPedPick)();
        }

        constexpr float LaneWidth = 5.f;
        float storyWidth = LaneWidth, storyFactor = 1.f / (16.f * LaneWidth);
        void SetLaneOperand(uintptr_t site, uintptr_t value)
        {
            host::WriteCode(site, reinterpret_cast<const BYTE*>(&value), sizeof(value));
        }
        template <size_t N> uintptr_t LaneSetting(const uintptr_t (&sites)[N], uintptr_t offset, float expected)
        {
            const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleA("SALF.asi"));
            const auto setting = base ? base + offset : (offset == salf::offset::LaneWidth ? 0x858C50u : 0x858EECu);
            for (auto site : sites)
            {
                uintptr_t current;
                std::memcpy(&current, reinterpret_cast<void*>(site), sizeof(current));
                Require(host::Matches(site - 2, "\xd8\x0d") && current == setting,
                        "unknown lane setting");
            }
            Require(std::abs(At<float>(setting) - expected) < .00001f, "unexpected lane spacing");
            return setting;
        }

        void SetGroup(bool vehicles, unsigned index, std::span<const int> models)
        {
            const unsigned capacity = vehicles ? 23 : 21;
            auto ids = reinterpret_cast<int16_t*>(vehicles ? CarGroups : PedGroups) + capacity * index;
            auto& count = reinterpret_cast<uint16_t*>(vehicles ? CarGroupSizes : PedGroupSizes)[index];
            count = 0;
            std::fill_n(ids, capacity, 2000);
            for (int model : models)
                if (model > 0 && (model < 2000 || (model >= CModelBindings::ExtendedStart &&
                                                   model < CModelBindings::ReservedStart)))
                {
                    Require(count < capacity, "SA traffic group overflow");
                    ids[count++] = int16_t(model);
                }
            Require(count != 0, "empty SA traffic group");
        }
    }

    int CTraffic::CreateCarGenerator(CVector position, float angle, int model, int primary, int secondary,
                                     int force, int alarm, int lock, int minDelay, int maxDelay)
    {
        // Both Stories games count script generators against the parked-car limit
        // (SLUS-21590 0x3D9480). SA opcode 014B exempts them, which can exhaust
        // the vehicle pool during scene loading. Use the native budgeted path.
        using Create = int(__cdecl*)(CVector, float, int, int16_t, int16_t, u8, u8, u8,
                                     uint16_t, uint16_t, u8, bool);
        // Stock CreateCarGenerator accepts only IDs 400..630. Use its native
        // allocation order and CCarGenerator::Setup for verified extended cars.
        if (!GetModuleHandleA("SALF.asi") && model >= CModelBindings::ExtendedStart)
        {
            Require(host::ModelInfo(model) && host::DirectsTo(0x6F3227, 0x6F2E50) &&
                    host::Matches(0x6F31C0, "\xb8\xed\x7a\xc2\x00"), "unknown SA generator layout");
            using Setup = void(__thiscall*)(void*, CVector, float, int, int16_t, int16_t, u8, u8, u8,
                                            uint16_t, uint16_t, u8, bool);
            for (int i = 0; i < 500; ++i)
            {
                auto entry = reinterpret_cast<u8*>(0xC27AD0 + 32 * i);
                if (entry[0x1D])
                    continue;
                reinterpret_cast<Setup>(0x6F2E50)(entry, position, angle, model, int16_t(primary), int16_t(secondary),
                                                  u8(force), u8(alarm), u8(lock), uint16_t(minDelay), uint16_t(maxDelay), 0, false);
                ++At<unsigned>(0xC279D4);
                return i;
            }
            return -1;
        }
        return reinterpret_cast<Create>(addr::CreateCarGenerator)(
            position, angle, model, int16_t(primary), int16_t(secondary), u8(force), u8(alarm),
            u8(lock), uint16_t(minDelay), uint16_t(maxDelay), 0, false);
    }

    void CTraffic::Save(uintptr_t address, size_t size)
    {
        if (!m_Saved.contains(address))
        {
            auto first = reinterpret_cast<const u8*>(address);
            m_Saved.emplace(address, Bytes(first, first + size));
        }
    }

    unsigned CTraffic::MountLibertyDrivers(const CModelInfo& models, CScriptEngine& engine, std::ostream& log)
    {
        using namespace addr;
        m_PreviousDriver = host::OriginalCall(SpecificDriverCall, FindSpecificDriver);
        m_PreviousAddPed = host::OriginalCall(AddOccupantCall, PopulationAddPed);
        Require(host::Matches(ClearPedSlots, "\x8b\x44\x24\x04\x57\x33\xff"), "Unknown SA ped slot cleanup");
        Require(host::Matches(ModelAddRef, "\x0f\xbf\x41\x0a\x66\xff\x41\x08") &&
                    host::Matches(ModelRemoveRef, "\x0f\xbf\x41\x0a\x66\xff\x49\x08"),
                "Unknown SA model reference binding");
        m_pLibertyModels = &models.Store();
        auto load = [&](int source)
        {
            const int id = models.GetModelId(source);
            auto info = host::ModelInfo(id);
            Require(models.IsStoryPed(id) && info, "Missing LCS traffic pedestrian");
            CStreaming::CModelRequest request(engine, id, true);
            Require(engine.ExecuteCommand(COMMAND_HAS_MODEL_LOADED, id), "Cannot load LCS traffic pedestrian");
            // Own a clump and TXD reference independent of mission streaming flags.
            reinterpret_cast<void(__thiscall*)(void*)>(ModelAddRef)(info);
            return id;
        };
        m_nDefaultPed = load(7);
        m_nTaxiDriver = load(9);
        log << "LCS occupants male01=" << m_nDefaultPed << " taxi_d=" << m_nTaxiDriver << "\n";

        const auto file = CGameResources::Active().m_Manifest.m_Root / install::LibertyDrivers;
        if (!fs::exists(file))
        {
            log << "LCS driver profiles unavailable, retaining IDE masks\n";
            return 0;
        }
        std::ifstream input(file, std::ios::binary);
        std::array<uint16_t, install::LibertyPedSlots> masks{};
        Require(input.read(reinterpret_cast<char*>(masks.data()), sizeof(masks)) && input.peek() == EOF,
                "Invalid LCS driver profiles");
        unsigned profiles = 0;
        for (unsigned source = 1; source < masks.size(); ++source)
        {
            const int id = models.GetModelId(source);
            if (!models.IsStoryPed(id))
                continue;
            const auto info = host::ModelInfo(id);
            Require(info != nullptr, "Missing LCS pedestrian model info");
            const auto address = uintptr_t(info) + PedDrivingMask;
            // Generated IDE rows leave this word empty. Keep explicit nonzero IDE overrides.
            if (!At<uint16_t>(address) && masks[source])
            {
                Save(address, sizeof(uint16_t));
                At<uint16_t>(address) = masks[source];
            }
            ++profiles;
        }
        return profiles;
    }

    int __cdecl CTraffic::SpecificDriver(int model)
    {
        // AddPedInCar applies the returned model only to the driver seat.
        if (ms_pOwner->m_pLibertyModels->IsTaxi(model))
            return ms_pOwner->m_nTaxiDriver;
        return reinterpret_cast<int(__cdecl*)(int)>(ms_pOwner->m_PreviousDriver)(model);
    }

    void* __cdecl CTraffic::AddOccupant(int type, int model, const CVector& position, bool wander)
    {
        // SA falls back to its own male01 after the zone, gang and RW object checks.
        // Translate only that fallback at the population call, never script-created actors.
        if (model == 7 && type == 4)
            model = ms_pOwner->m_nDefaultPed;
        using AddPed = void*(__cdecl*)(int, int, const CVector&, bool);
        return reinterpret_cast<AddPed>(ms_pOwner->m_PreviousAddPed)(type, model, position, wander);
    }

    namespace
    {
        constexpr uintptr_t ChoosePoliceModel = 0x421980;
        constexpr uintptr_t SetPursuitCop = 0x563060, IsInPursuit = 0x562330;
        constexpr uintptr_t PursuitWeapon = 0x68BAD0;

        void __fastcall SelectPursuitWeapon(void* task, void*, u8* officer)
        {
            // SA's SetWeapon keeps any active weapon above one star, including
            // a nightstick drawn at one star. Re-evaluate that case only.
            const auto slot = officer[PedActiveWeaponSlot];
            if (officer[PedCreatedByOffset] == 1 && slot < 13 &&
                At<int>(uintptr_t(officer + PedWeapons + slot * WeaponSize)) == 3)
            {
                const auto* wanted = reinterpret_cast<u8*(__cdecl*)(int)>(FindPlayerWanted)(-1);
                if (wanted[WantedLevel] >= 2 && !(wanted[WantedFlags] & 7))
                {
                    // Preserve the native shotgun/pistol preference. Do not
                    // give equipment to a disarmed or script-controlled cop.
                    for (int type : {25, 22})
                        if (reinterpret_cast<bool(__thiscall*)(void*, int)>(0x5DF300)(officer, type))
                        {
                            reinterpret_cast<void(__thiscall*)(void*, int)>(0x5E6280)(officer, type);
                            return;
                        }
                }
            }
            reinterpret_cast<void(__thiscall*)(void*, u8*)>(PursuitWeapon)(task, officer);
        }

        // CTaskComplexPolicePursuit can be started twice on the same officer.
        // CWanted::SetPursuitCop takes another slot even for an existing cop,
        // while RemovePursuitCop only removes the first occurrence.
        bool __fastcall JoinPursuit(u8* wanted, void*, void* officer)
        {
            using Pursuit = bool(__thiscall*)(void*, void*);
            if (officer && reinterpret_cast<Pursuit>(IsInPursuit)(wanted, officer))
                return wanted[WantedPursuit + 1] && !(wanted[WantedFlags] & 7);
            return reinterpret_cast<Pursuit>(SetPursuitCop)(wanted, officer);
        }

        // SA 1.0 US CRoadBlocks::GenerateRoadBlockPedsForCar switches on
        // the vehicle role in EAX. Keep EDI pointing at the real vehicle.
        __attribute__((naked)) void RoadBlockRole()
        {
            __asm__("movzwl 0x22(%edi), %eax\nmovswl _StoriesVehicleRoles(,%eax,2), %eax\naddl $-427, %eax\nret");
        }
    }

    int __cdecl CTraffic::ChoosePoliceCar(int ignoreBike)
    {
        const auto id = reinterpret_cast<int(__cdecl*)(int)>(ChoosePoliceModel)(ignoreBike);
        const auto& models = ms_pOwner->m_PoliceModels;
        const auto it = models.find(id);
        return it != models.end() ? it->second : id;
    }

    int __cdecl CTraffic::ChoosePursuitCar(int)
    {
        using namespace addr;
        // During a bike rotation the sedan can be evicted. Request it for
        // the next dispatch and keep the loaded patrol available meanwhile.
        const int car = ChoosePoliceCar(1);
        if (car >= 0)
            return car;
        reinterpret_cast<void(__cdecl*)(int, int)>(RequestModel)(At<int>(DefaultCopCars), 0);
        return ChoosePoliceCar(0);
    }

    void CTraffic::BindPolice(const CModelInfo& models, bool vcs, int policeHeli, std::ostream& log)
    {
        // SA 1.0 US streams these independently of the regional cop tables.
        // Keep CWanted, its overrides, random selection and release policy.
        // SALF relocates CStreamingInfo, including absolute load-state operands.
        const auto stream = At<uintptr_t>(StreamingInfoArray);
        Require(stream != 0, "Missing SA streaming info");
        const auto& bindings = CGameResources::Active().m_Bindings;
        for (const auto& [source, binding] : bindings.m_VehicleSlots)
        {
            const int role = bindings.VehicleRole(binding.first);
            // The original Barracks precedes the second LCS truck sharing
            // its chassis. Keep the first binding in source model order.
            if (role == 427 || role == 432 || role == 433 || role == 490)
                m_PoliceModels.try_emplace(role, binding.first);
        }
        for (int i = 0; i < 3; ++i)
        {
            const int model = models.GetModelId((vcs ? 9 : 2) + i);
            Require(models.IsStoryPed(model), "Missing Stories response officer");
            m_PoliceModels.emplace(285 + i, model);
        }
        if (policeHeli)
            m_PoliceModels.emplace(497, models.GetModelId(policeHeli));

        auto save = [&](uintptr_t site, unsigned size)
        {
            const auto* first = reinterpret_cast<const u8*>(site);
            m_DispatchCode.emplace(site, Bytes(first, first + size));
        };
        auto operand = [&](uintptr_t site, unsigned expected, unsigned value)
        {
            unsigned current;
            std::memcpy(&current, reinterpret_cast<const void*>(site), sizeof(current));
            Require(current == expected, "Unsupported SA police dispatch operand");
            save(site, sizeof(value));
            host::WriteCode(site, reinterpret_cast<const BYTE*>(&value), sizeof(value));
        };
        auto bind = [&](int role, std::initializer_list<uintptr_t> ids, std::initializer_list<uintptr_t> states)
        {
            const auto found = m_PoliceModels.find(role);
            if (found == m_PoliceModels.end())
                return;
            const int model = found->second;
            Require(model > 0 && host::ModelInfo(model), "Missing Stories dispatch model");
            for (const auto site : ids)
                operand(site, role, model);
            for (const auto site : states)
                operand(site, stream + 20 * role + 16, stream + 20 * model + 16);
            log << "SERVICE dispatch role=" << role << " model=" << model << "\n";
        };
        // Request, release, roadblock selection, officer construction and
        // the matching residency checks for ground and helicopter support.
        bind(427, {0x40B723, 0x40B73E, 0x461BE7}, {0x40B748, 0x42199A});
        bind(490, {0x40B778, 0x40B793, 0x461BCC}, {0x40B79D, 0x4219D7});
        bind(432, {0x40B7CD, 0x40B7FE}, {0x40B815, 0x421A03});
        bind(433, {0x40B7D9, 0x40B7F4, 0x461BB1}, {0x40B808, 0x421A0B});
        bind(285, {0x40B72F, 0x40B754, 0x461339, 0x5DDD90}, {0x4219A2, 0x6C6A26});
        bind(286, {0x40B784, 0x40B7A9, 0x461353, 0x5DDDD0}, {0x4219DF});
        bind(287, {0x40B7E5, 0x40B81D, 0x46136D, 0x5DDE10}, {0x421A13});
        bind(497, {0x40B841, 0x40B891, 0x6C79CF}, {0x6C7A98});
        // SALF may have replaced these comparisons with calls to its own
        // three-title lookup. Match the mounted models for Stories only.
        auto compare = [&](uintptr_t site, int role, const char (&original)[7])
        {
            if (!m_PoliceModels.contains(role))
                return;
            if (!host::Matches(site, original))
            {
                Require(At<u8>(site + 5) == 0x90, "Unsupported SA service model comparison");
                host::OriginalCall(site, 0);
            }
            save(site, 6);
            BYTE code[6];
            std::memcpy(code, original, sizeof(code));
            const auto id = uint16_t(m_PoliceModels.at(role));
            std::memcpy(code + (role == 497 ? 4 : 2), &id, sizeof(id));
            host::WriteCode(site, code, sizeof(code));
        };
        compare(0x430884, 490, "\x81\xff\xea\x01\x00\x00"); // FBI driving style
        compare(0x461CC0, 433, "\x81\xfd\xb1\x01\x00\x00"); // Barracks orientation
        compare(0x6C7172, 497, "\x66\x81\x7e\x22\xf1\x01"); // police searchlight
        Require(host::DirectsTo(0x68BD5B, SetPursuitCop), "Unsupported SA pursuit registration");
        save(0x68BD5B, 5);
        host::Branch(0x68BD5B, uintptr_t(&JoinPursuit), 0xE8);
        Require(host::DirectsTo(0x690A48, PursuitWeapon), "Unsupported SA pursuit weapon selection");
        save(0x690A48, 5);
        host::Branch(0x690A48, uintptr_t(&SelectPursuitWeapon), 0xE8);
        for (auto site : {0x42C320, 0x43020E, 0x430283})
        {
            Require(host::DirectsTo(site, ChoosePoliceModel), "Unsupported SA police selector");
            save(site, 5);
            // Keep bike rotation for ambient patrols. The dedicated pursuit
            // slot needs a car for SA's blocking and ramming missions.
            host::Branch(site, uintptr_t(site == 0x43020E ? &ChoosePursuitCar : &ChoosePoliceCar), 0xE8);
        }
        constexpr uintptr_t roadBlock = 0x46130F;
        Require(host::Matches(roadBlock, "\x0f\xbf\x47\x22\x05\x55\xfe\xff\xff") ||
                    (GetModuleHandleA("SALF.asi") && At<u8>(roadBlock) == 0xE9 &&
                     host::Matches(roadBlock + 5, "\x55\xfe\xff\xff")),
                "Unsupported SA roadblock occupants");
        save(roadBlock, 9);
        host::ReplaceWithCall(roadBlock, uintptr_t(&RoadBlockRole), 9);
    }

    void CTraffic::Mount(const CPathFind& graph, const CModelInfo& models, CScriptEngine& engine,
                         int policeHeli, std::ostream& log)
    {
        using namespace addr;
        previousCycle = host::OriginalCall(UpdatePopCycleCall, addr::UpdatePopCycle);
        previousPedPick = host::OriginalCall(RotatePedCall, PickPedModel);
        Require(At<u8>(PedTableOperand() - 1) == 0xbe, "unsupported SA pedestrian rotation");
        const auto load = host::Matches(LoadPathStream, "\xe9\x5b\xcd\x11\x01") ? 0x156F750 : LoadPathStream;
        const auto unload = host::Matches(UnloadPathArea, "\xe9\xbb\x6e\x11\x01") ? 0x1563FB0 : UnloadPathArea;
        Require(!ms_pOwner && host::DirectsTo(addr::ScenePathRequest(), RequestModel) &&
                    host::SupportsExtendedModels() &&
                    host::Matches(load, "\x53\x8b\x5c\x24\x08") &&
                    host::Matches(unload, "\x53\x56\x57\x8b\x7c\x24\x10"),
                "unsupported SA traffic binding");
        const auto width = LaneSetting(LaneWidthSites, salf::offset::LaneWidth, 5.4f);
        const auto scale = LaneSetting(WidthFactorSites, salf::offset::LaneWidthFactor, 1.f / (16.f * 5.4f));
        auto& paths = At<tPaths>(ThePaths);
        for (unsigned a = 0; a < 64; ++a)
            Require(!paths.nodes[a] && !paths.navigation[a] && !paths.links[a] && !paths.indices[a] &&
                        !paths.lengths[a] && !paths.crossings[a], "SA map already owns exterior path slots");
        m_Network = std::make_unique<CPathNetwork>(graph);
        unsigned links = 0, navigation = 0;
        for (unsigned a = 0; a < 64; ++a)
        {
            const auto& area = m_Network->areas[a];
            auto bytes = area.Encode();
            struct { u8* data; unsigned length; } buffer{bytes.data(), bytes.size()};
            auto stream = reinterpret_cast<void*(__cdecl*)(int, int, void*)>(StreamOpen)(3, 1, &buffer);
            Require(stream != nullptr, "SA traffic sector stream");
            reinterpret_cast<void(__thiscall*)(tPaths*, void*, int)>(LoadPathStream)(&paths, stream, a);
            reinterpret_cast<int(__cdecl*)(void*, void*)>(StreamClose)(stream, nullptr);
            m_Areas[a] = paths.nodes[a];
            Require(m_Areas[a] && paths.counts[0][a] == area.nodes.size() &&
                        paths.counts[3][a] == area.navigation.size() && paths.counts[4][a] == area.links.size(),
                    "SA sector load mismatch");
            links += area.links.size();
            navigation += area.navigation.size();
        }
        // roadblox.dat addresses belong to the original map. CRoadBlocks
        // dereferences two navigation links without checking the node index.
        // Pick through roads from the same live graph that owns ThePaths.
        constexpr uintptr_t count = 0xA43580, gates = 0xA43438, blocks = 0xA435A0;
        using Entries = std::array<CPathNetwork::tAddress, 325>;
        std::vector<CPathNetwork::tAddress> candidates, marked;
        for (const auto& area : m_Network->areas)
            for (unsigned i = 0; i < area.vehicles; ++i)
            {
                const auto& node = area.nodes[i];
                if ((node.flags & 0x1bf) != 2 || node.first < 0 ||
                    size_t(node.first + 1) >= area.indices.size())
                    continue;
                const auto a = Link(area.indices[node.first]);
                const auto b = Link(area.indices[node.first + 1]);
                if (a && b && (a->x != b->x || a->y != b->y))
                {
                    candidates.push_back(node.address);
                    if (node.flags & 0x40)
                        marked.push_back(node.address);
                }
            }
        // VCS marks eligible junction-free roads. The LCS road table has
        // no such marks, so use open, non-dead-end land links there.
        if (!marked.empty())
            candidates.swap(marked);
        Save(count, sizeof(int));
        constexpr uintptr_t dynamicRoadBlocks = 0xA43584;
        Save(dynamicRoadBlocks, 1);
        At<bool>(dynamicRoadBlocks) = false;
        Save(gates, 325);
        Save(blocks, sizeof(Entries));
        auto& entries = At<Entries>(blocks);
        const auto size = std::min(candidates.size(), entries.size());
        for (unsigned i = 0; i < size; ++i)
            entries[i] = candidates[i * candidates.size() / size];
        std::memset(reinterpret_cast<void*>(gates), 1, entries.size());
        At<int>(count) = int(size);
        log << "TRAFFIC roadblocks=" << size << " candidates=" << candidates.size() << "\n";
        Save(PedDensity, 4);
        Save(CarDensity, 4);
        Save(PedGroups, 57 * 21 * 2);
        Save(PedGroupSizes, 57 * 2);
        Save(CarGroups, 34 * 23 * 2);
        Save(CarGroupSizes, 34 * 2);
        Save(GroupPercentages, 480 * 18);
        Save(ZonePedLimit, 480);
        Save(ZoneCarLimit, 480);
        Save(CarTargets, 7 * 4);
        Save(DealerTarget, 4);
        Save(BoatsNeeded, 1);
        // Four regional entries. The following bike and biker entries are separate.
        auto setRegional = [this](uintptr_t base, int id)
        {
            if (id <= 0)
                return;
            Save(base, 4 * sizeof(int));
            std::fill_n(reinterpret_cast<int*>(base), 4, id);
        };
        // CStreaming chooses service vehicles independently of the
        // traffic groups. Bind the active title's extended model slots.
        for (const auto& [model, vehicle] : models.m_Vehicles)
        {
            const auto& name = vehicle.name;
            const auto table = name == "POLICEM" || name == "POLICAR" ? DefaultCopCars
                             : name == "AMBULAN" ? DefaultAmbulances
                             : name == "FIRETRK" ? DefaultFireEngines : 0;
            if (table && model > 0)
            {
                setRegional(table, model);
                log << "SERVICE model=" << name << " slot=" << model << "\n";
            }
        }
        unsigned profiles = 0;
        if (graph.HasTrafficData())
        {
            const auto& data = graph.Data();
            uintptr_t* table;
            std::memcpy(&table, reinterpret_cast<void*>(ModelTableOperand), sizeof(table));
            for (unsigned i = 1; i < data.types.size(); ++i)
            {
                const int id = models.GetModelId(i);
                const int type = data.types[i];
                if (id <= 0 || !models.IsStoryPed(id) || type < 4 || !table[id])
                    continue;
                const auto base = table[id];
                Save(base + PedModelType, 10);
                At<int>(base + PedModelType) = type >= 16 ? type + 2 : type;
                At<int>(base + PedModelStats) = data.statIndex[i] + (data.statIndex[i] >= 13);
                At<uint16_t>(base + PedDrivingMask) = uint16_t(data.drivers[i]);
                ++profiles;
            }
            // SA may request male01 when none of the current zone models
            // can drive. Keep one real civilian resident for that path.
            m_PreviousAddPed = host::OriginalCall(AddOccupantCall, PopulationAddPed);
            for (unsigned source = 1; source < data.types.size(); ++source)
            {
                if (data.types[source] != 4)
                    continue;
                const int id = models.GetModelId(source);
                if (id <= 0 || !models.IsStoryPed(id))
                    continue;
                CStreaming::CModelRequest request(engine, id, true);
                auto info = host::ModelInfo(id);
                if (info && engine.ExecuteCommand(COMMAND_HAS_MODEL_LOADED, id))
                {
                    reinterpret_cast<void(__thiscall*)(void*)>(ModelAddRef)(info);
                    m_nDefaultPed = id;
                    log << "VCS occupant fallback source=" << source << " slot=" << id << "\n";
                    break;
                }
            }
            // Native cop, medic and fire constructors resolve their regional defaults.
            for (auto [base, model] : {std::pair{DefaultCops, 8}, {DefaultMedics, 12}, {DefaultFiremen, 13}})
                setRegional(base, models.GetModelId(model));
            for (unsigned i = 0; i < 9; ++i)
            {
                std::array<int, 25> ids{};
                for (unsigned j = 0; j < data.sizes[i]; ++j)
                    ids[j] = models.GetModelId(data.vehicles[i][j]);
                SetGroup(true, i, ids);
            }
            std::vector<int> boats;
            for (unsigned i = 9; i < 13; ++i)
                for (unsigned j = 0; j < data.sizes[i]; ++j)
                    boats.push_back(models.GetModelId(data.vehicles[i][j]));
            SetGroup(true, 29, boats);
        }
        else
        {
            // Resolve the active LCS slots. Negative classes are mission and
            // service vehicles. Boats have their own generator and no LCS roads.
            std::array<std::vector<int>, 9> cars;
            unsigned classChanges = 0;
            profiles = MountLibertyDrivers(models, engine, log);
            setRegional(DefaultCops, models.GetModelId(1));
            setRegional(DefaultMedics, models.GetModelId(5));
            setRegional(DefaultFiremen, models.GetModelId(6));
            for (const auto& [model, vehicle] : models.m_Vehicles)
            {
                if (vehicle.frequency > 0 && unsigned(vehicle.vehicleClass) < cars.size())
                {
                    // LCS and SA use the same first nine class bits. The chassis
                    // donor can have a different class, including SA's ignore (-1).
                    const auto info = host::ModelInfo(model);
                    Require(info != nullptr, "Missing LCS traffic vehicle model");
                    const auto address = uintptr_t(info) + VehicleModelClass;
                    if (At<int8_t>(address) != vehicle.vehicleClass)
                    {
                        Save(address, sizeof(int8_t));
                        At<int8_t>(address) = int8_t(vehicle.vehicleClass);
                        ++classChanges;
                    }
                    cars[vehicle.vehicleClass].push_back(model);
                }
            }
            log << "LCS traffic class corrections=" << classChanges << "\n";
            for (unsigned i = 0; i < cars.size(); ++i)
                SetGroup(true, i, cars[i]);
        }
        // StreamCopModels has an independent fifth vehicle and rider. Resolve
        // the original bike role in the mounted title. A title without this
        // role keeps its own regional patrol car during the bike rotation.
        constexpr uintptr_t bikeModel = DefaultCopCars + 4 * sizeof(int);
        constexpr uintptr_t bikerModel = DefaultCops + 4 * sizeof(int);
        const auto& bindings = CGameResources::Active().m_Bindings;
        const auto bike = std::find_if(models.m_Vehicles.begin(), models.m_Vehicles.end(), [&](const auto& entry)
                                       { return bindings.VehicleRole(entry.first) == At<int>(bikeModel); });
        const int patrol = bike != models.m_Vehicles.end() ? bike->first : At<int>(DefaultCopCars);
        const int cop = At<int>(DefaultCops);
        if (models.m_Vehicles.contains(patrol) && models.IsStoryPed(cop))
        {
            Save(bikeModel, sizeof(int));
            Save(bikerModel, sizeof(int));
            At<int>(bikeModel) = patrol;
            At<int>(bikerModel) = cop;
            log << "SERVICE bike rotation vehicle=" << patrol << " officer=" << cop << "\n";
        }
        if (GetModuleHandleA("SALF.asi"))
        {
            Save(width, 4);
            Save(scale, 4);
            At<float>(width) = LaneWidth;
            At<float>(scale) = 1.f / (16.f * LaneWidth);
        }
        else
        {
            // SA shares the constants with unrelated code. Redirect only traffic.
            for (auto site : LaneWidthSites)
                SetLaneOperand(site, uintptr_t(&storyWidth));
            for (auto site : WidthFactorSites)
                SetLaneOperand(site, uintptr_t(&storyFactor));
        }
        BindPolice(models, graph.HasTrafficData(), policeHeli, log);
        ms_pOwner = this;
        m_bMounted = true;
        if (m_pLibertyModels)
            host::Branch(SpecificDriverCall, uintptr_t(&SpecificDriver), 0xe8);
        if (m_nDefaultPed >= 0)
            host::Branch(AddOccupantCall, uintptr_t(&AddOccupant), 0xe8);
        host::Branch(RotatePedCall, uintptr_t(&PickReplacementPed), 0xe8);
        host::Branch(addr::ScenePathRequest(), uintptr_t(&RequestScenePath), 0xe8);
        host::Branch(UpdatePopCycleCall, uintptr_t(&UpdatePopCycle), 0xe8);
        Suspend();
        SyncClosures(graph, false);
        log << "SA_PATHS sectors=64 nodes=" << ResidentNodes() << " sourceNodes=" << graph.NodeCount()
            << " links=" << links
            << " navigation=" << navigation << " profiles=" << profiles << " laneWidth=" << LaneWidth << "\n"
            << std::flush;
    }

    unsigned CTraffic::ResidentNodes() const
    {
        unsigned count = 0;
        const auto& paths = At<tPaths>(addr::ThePaths);
        for (unsigned a = 0; a < m_Areas.size(); ++a)
            if (m_Areas[a] && m_Areas[a] == paths.nodes[a])
                count += paths.counts[0][a];
        return count;
    }

    const CTraffic::tAutoPilot& CTraffic::AutoPilot(const u8* vehicle)
    {
        return *reinterpret_cast<const tAutoPilot*>(vehicle + addr::VehicleAutoPilot);
    }

    const CPathNetwork::tNode* CTraffic::Node(CPathNetwork::tAddress address) const
    {
        if (address.area >= 64 || !m_Network || address.id >= m_Network->areas[address.area].nodes.size())
            return nullptr;
        auto ptr = At<tPaths>(addr::ThePaths).nodes[address.area];
        return ptr && ptr == m_Areas[address.area] ? ptr + address.id : nullptr;
    }

    const CPathNetwork::tNavigation* CTraffic::Link(uint16_t index) const
    {
        const auto area = index >> 10;
        auto& paths = At<tPaths>(addr::ThePaths);
        if (!m_Network || paths.nodes[area] != m_Areas[area] || !paths.navigation[area] ||
            (index & 1023u) >= m_Network->areas[area].navigation.size())
            return nullptr;
        return paths.navigation[area] + (index & 1023);
    }

    void CTraffic::SyncClosures(const CPathFind& graph, bool boats)
    {
        if (!m_bMounted || (m_nGeneration == graph.Generation() && m_bBoats == boats))
            return;
        for (unsigned i = 0; i < m_Network->addresses.size(); ++i)
        {
            const auto a = m_Network->addresses[i];
            if (a.area == 0xffff)
                continue;
            auto node = const_cast<tNode*>(Node(a));
            Require(node != nullptr, "SA exterior path sector lost");
            const bool closed = graph.Closed(i) || (!boats && graph.Water(i));
            node->flags = (node->flags & ~0x20u) | (closed ? 0x20u : 0u);
        }
        // SA checks this bit on the current link even after a car has joined the road.
        for (const auto index : m_Network->bridgeLinks)
        {
            auto* link = const_cast<tNavigation*>(Link(index));
            Require(link != nullptr, "SA bridge navigation link lost");
            link->light = uint16_t((link->light & ~4u) | (graph.BridgeLights() ? 4u : 0u));
        }
        m_nGeneration = graph.Generation();
        m_bBoats = boats;
    }

    void CTraffic::Suspend()
    {
        if (!m_bMounted)
            return;
        m_bActive = false;
        At<float>(addr::PedDensity) = At<float>(addr::CarDensity) = 0;
        UpdateTargets();
    }

    void CTraffic::SetCivilianGroup(const std::array<int, 16>& slots, const CModelInfo& models, bool changedGroup)
    {
        using namespace addr;
        std::array<int, 16> peds{};
        for (unsigned i = 0; i < peds.size(); ++i)
        {
            const int id = slots[i];
            if (id > 0)
                peds[i] = models.GetModelId(id);
        }
        auto groups = reinterpret_cast<const unsigned(*)[3]>(PedTranslation);
        for (unsigned i = 0; i < 18; ++i)
            for (auto slot : groups[i])
            {
                Require(slot < 42, "unknown SA civilian group");
                SetGroup(false, slot, peds);
            }
        if (changedGroup)
            At<int>(StreamZoneType) = -1;
    }

    void CTraffic::Configure(const CPathFind& paths, const tTrafficData::tRecord& info, const Gangs& gangs,
                             const CModelInfo& models, float pedDensity, float carDensity)
    {
        using namespace addr;
        if (!m_bMounted)
            return;
        At<float>(PedDensity) = pedDensity;
        At<float>(CarDensity) = carDensity;
        if (m_bActive && info == m_Info && m_Gangs == gangs)
            return;
        const bool changedGroup = !m_bActive || info[35] != m_Info[35];
        m_Info = info;
        const auto* bank = paths.HasTrafficData() ? &paths.Data() : nullptr;
        const auto& civilians = bank ? bank->pedestrians.at(info[35]) : paths.m_PedGroups.at(info[35]);
        SetCivilianGroup(civilians, models, changedGroup);
        // The bootstrap can leave SA civilians in the random slots until the
        // next zone stream. Release those slots before the first outdoor spawn.
        if (m_nDefaultPed >= 0 && !m_bActive)
        {
            const int* slots;
            std::memcpy(&slots, reinterpret_cast<const void*>(PedTableOperand()), sizeof(slots));
            if (std::any_of(slots, slots + 8, [&](int id) { return id >= 0 && !models.IsStoryPed(id); }))
                reinterpret_cast<void(__cdecl*)(unsigned)>(ClearPedSlots)(8);
        }
        auto groups = reinterpret_cast<const unsigned(*)[3]>(PedTranslation);
        float gangPeds = 0, gangCars = 0;
        for (unsigned i = 0; i < gangs.size(); ++i)
        {
            const auto& gang = gangs[i];
            const auto slot = groups[18 + i][0];
            Require(slot < 52 && slot >= 42, "unknown SA gang group");
            if (m_Gangs[i] != gang)
            {
                At<uint16_t>(StreamGangs) &= ~(1u << i);
                At<uint16_t>(StreamGangCars) &= ~(1u << i);
            }
            const bool hasMembers = gang.peds[0] > 0 || gang.peds[1] > 0;
            if (hasMembers)
                SetGroup(false, slot, gang.peds);
            if (gang.car >= 400)
                SetGroup(true, 18 + i, std::span(&gang.car, 1));
            const int p = hasMembers ? std::max(0, info[25 + i] - info[i ? 24 + i : 34]) : 0;
            const int c = hasMembers && gang.car >= 400 ? std::max(0, info[14 + i] - info[i ? 13 + i : 23]) : 0;
            gangPeds += p * .001f;
            gangCars += c * .001f;
            m_GangStrength[i] = u8(std::min(100, (std::max(p, c) + 9) / 10));
        }
        m_Gangs = gangs;
        auto setTargets = [](auto& out, float total, float cop, float gang)
        {
            cop = std::clamp(cop, 0.f, 1.f);
            gang = std::clamp(gang, 0.f, 1.f - cop);
            out[0] = total * (1 - cop - gang);
            out[1] = total * cop;
            out[2] = total * gang;
        };
        // LCS supplies per-zone counts. Bound them to the Stories host
        // budget without applying the VCS combined vehicle/pedestrian curve.
        const float cars = bank ? std::min(float(bank->carLimit), info[0] * bank->carMultiplier)
                                : std::min(16.f, float(info[0]));
        const float walkers = bank ? std::min(float(bank->pedLimit), (info[24] + info[0]) * bank->pedMultiplier)
                                   : std::min(25.f, float(info[24]));
        setTargets(m_CarTargets, cars, info[23] * .001f, gangCars);
        setTargets(m_PedTargets, walkers, info[34] * .001f, gangPeds);

        // A single SA exterior zone is mounted. Give its native streamer the
        // current Stories mix in every time slot so an hour boundary is atomic.
        std::array<u8, 18> shares{};
        unsigned previous = 0;
        for (unsigned i = 0; i < 9; ++i)
        {
            const unsigned cumulative = info[9] ? std::clamp(100u * info[i + 1] / info[9], previous, 100u) : 100u;
            shares[i] = u8(cumulative - previous);
            previous = cumulative;
        }
        for (unsigned i = 0; i < 480; ++i)
            std::memcpy(reinterpret_cast<u8*>(GroupPercentages) + i * 18, shares.data(), 18);
        std::fill_n(reinterpret_cast<u8*>(ZoneCarLimit), 480, u8(std::ceil(cars)));
        std::fill_n(reinterpret_cast<u8*>(ZonePedLimit), 480, u8(std::ceil(walkers)));
        m_bActive = true;
        UpdateTargets();
        if (At<u8*>(PopulationZone))
            reinterpret_cast<void(__cdecl*)()>(ReclassifyCars)();
    }

    void CTraffic::UpdateTargets()
    {
        using namespace addr;
        std::fill_n(reinterpret_cast<float*>(CarTargets), 7, 0.f);
        At<float>(DealerTarget) = 0.f;
        if (!m_bActive)
            return;
        std::memcpy(reinterpret_cast<void*>(CarTargets), m_CarTargets.data(), sizeof(m_CarTargets));
        std::memcpy(reinterpret_cast<void*>(PedTargets), m_PedTargets.data(), sizeof(m_PedTargets));
        if (auto zone = At<u8*>(PopulationZone))
        {
            Save(uintptr_t(zone), 11);
            std::copy(m_GangStrength.begin(), m_GangStrength.end(), zone);
            zone[10] = 0;
        }
        if (!m_bBoats)
            At<bool>(BoatsNeeded) = false;
    }

    void __cdecl CTraffic::UpdatePopCycle()
    {
        reinterpret_cast<void(__cdecl*)()>(previousCycle)();
        if (ms_pOwner)
            ms_pOwner->UpdateTargets();
    }

    CTraffic::~CTraffic()
    {
        using namespace addr;
        for (const auto& [site, bytes] : m_DispatchCode)
            host::WriteCode(site, bytes.data(), bytes.size());
        if (ms_pOwner == this)
        {
            if (m_PreviousDriver && host::DirectsTo(SpecificDriverCall, uintptr_t(&SpecificDriver)))
                host::Branch(SpecificDriverCall, m_PreviousDriver, 0xe8);
            if (m_PreviousAddPed && host::DirectsTo(AddOccupantCall, uintptr_t(&AddOccupant)))
                host::Branch(AddOccupantCall, m_PreviousAddPed, 0xe8);
            if (host::DirectsTo(RotatePedCall, uintptr_t(&PickReplacementPed)))
                host::Branch(RotatePedCall, previousPedPick, 0xe8);
            if (host::DirectsTo(UpdatePopCycleCall, uintptr_t(&UpdatePopCycle)))
                host::Branch(UpdatePopCycleCall, previousCycle, 0xe8);
            if (host::DirectsTo(addr::ScenePathRequest(), uintptr_t(&RequestScenePath)))
                host::Branch(addr::ScenePathRequest(), RequestModel, 0xe8);
            if (!GetModuleHandleA("SALF.asi"))
            {
                for (auto site : LaneWidthSites)
                    SetLaneOperand(site, 0x858C50);
                for (auto site : WidthFactorSites)
                    SetLaneOperand(site, 0x858EEC);
            }
            // The next world must pick its own ped groups, even in the same zone.
            At<int>(StreamZoneType) = -1;
            At<uint16_t>(StreamGangs) = At<uint16_t>(StreamGangCars) = 0;
            ms_pOwner = nullptr;
        }
        for (int id : {m_nDefaultPed, m_nTaxiDriver})
            if (id >= 0)
                if (auto info = host::ModelInfo(id))
                    reinterpret_cast<void(__thiscall*)(void*)>(ModelRemoveRef)(info);
        for (auto& [address, bytes] : m_Saved)
            std::memcpy(reinterpret_cast<void*>(address), bytes.data(), bytes.size());
        auto& paths = At<tPaths>(ThePaths);
        for (unsigned a = 0; a < m_Areas.size(); ++a)
            if (m_Areas[a] && paths.nodes[a] == m_Areas[a])
            {
                reinterpret_cast<void(__thiscall*)(tPaths*, int)>(UnloadPathArea)(&paths, a);
                for (auto& count : paths.counts)
                    count[a] = 0;
            }
    }
}
