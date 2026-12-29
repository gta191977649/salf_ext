#include "Platform/SA/Traffic.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Platform/SALF/Offsets.h"
#include "Streaming/ModelInfo.h"

namespace stories::sa
{
    namespace
    {
        using namespace addr;
        uintptr_t previousCycle = 0;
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

        // SALF rebases the DAT model range in the scene loader. Its ordinary
        // unconditional request would replace the resident graph with empty DATs.
        void __cdecl RequestScenePath(int model, int flags)
        {
            const unsigned area = unsigned(model) - PathModelFirst;
            if (area < 64 && At<tPaths>(ThePaths).nodes[area])
                return;
            reinterpret_cast<void(__cdecl*)(int, int)>(RequestModel)(model, flags);
        }

        constexpr float LaneWidth = 5.f;
        template <size_t N> uintptr_t LaneSetting(const uintptr_t (&sites)[N], uintptr_t offset, float expected)
        {
            const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleA("SALF.asi"));
            const auto setting = base + offset;
            for (auto site : sites)
            {
                uintptr_t current;
                std::memcpy(&current, reinterpret_cast<void*>(site), sizeof(current));
                Require(base && host::Matches(site - 2, "\xd8\x0d") && current == setting,
                        "unknown SALF lane setting");
            }
            Require(std::abs(At<float>(setting) - expected) < .00001f, "unexpected SALF lane spacing");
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
                if (model > 0 && model < 2000)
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

    void CTraffic::Mount(const CPathFind& graph, const CModelInfo& models, std::ostream& log)
    {
        using namespace addr;
        previousCycle = host::OriginalCall(UpdatePopCycleCall, addr::UpdatePopCycle);
        Require(!ms_pOwner && host::DirectsTo(ScenePathRequest, RequestModel) &&
                    host::Matches(ScenePathRequest - 15, "\x8d\xbd\x92\xfc\x00\x00") &&
                    host::Matches(LoadPathStream, "\x53\x8b\x5c\x24\x08") &&
                    host::Matches(UnloadPathArea, "\x53\x56\x57\x8b\x7c\x24\x10") &&
                    host::Matches(ModelTableInstruction, "\x8b\x14\x8d"),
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
        const auto& data = graph.Data();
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
        uintptr_t* table;
        std::memcpy(&table, reinterpret_cast<void*>(ModelTableOperand), sizeof(table));
        unsigned profiles = 0;
        for (unsigned i = 1; i < data.types.size(); ++i)
        {
            const int id = models.GetModelId(i);
            const int type = data.types[i];
            if (id <= 0 || id >= 300 || type < 4 || !table[id])
                continue;
            const auto base = table[id];
            Save(base + PedModelType, 10);
            At<int>(base + PedModelType) = type >= 16 ? type + 2 : type;
            At<int>(base + PedModelStats) = data.statIndex[i] + (data.statIndex[i] >= 13);
            At<uint16_t>(base + PedDrivingMask) = uint16_t(data.drivers[i]);
            ++profiles;
        }
        // Native cop, medic and fire constructors resolve their regional defaults.
        for (auto [base, model] : {std::pair{DefaultCops, 8}, {DefaultMedics, 12}, {DefaultFiremen, 13}})
        {
            const int id = models.GetModelId(model);
            if (id <= 0)
                continue;
            Save(base, 4 * sizeof(int));
            std::fill_n(reinterpret_cast<int*>(base), 4, id);
        }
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
        Save(width, 4);
        Save(scale, 4);
        At<float>(width) = LaneWidth;
        At<float>(scale) = 1.f / (16.f * LaneWidth);
        ms_pOwner = this;
        m_bMounted = true;
        host::Branch(ScenePathRequest, uintptr_t(&RequestScenePath), 0xe8);
        host::Branch(UpdatePopCycleCall, uintptr_t(&UpdatePopCycle), 0xe8);
        Suspend();
        SyncClosures(graph, false);
        log << "SA_PATHS sectors=64 nodes=" << ResidentNodes() << " sourceNodes=" << data.nodes.size()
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

    void CTraffic::Configure(const tTrafficData& data, const tTrafficData::tRecord& info, const Gangs& gangs,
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
        std::array<int, 16> peds{};
        for (unsigned i = 0; i < peds.size(); ++i)
        {
            const int id = data.pedestrians[info[35]][i];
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
        const float cars = std::min(float(data.carLimit), info[0] * data.carMultiplier);
        const float walkers = std::min(float(data.pedLimit), (info[24] + info[0]) * data.pedMultiplier);
        setTargets(m_CarTargets, cars, info[23] * .001f, gangCars);
        setTargets(m_PedTargets, walkers, info[34] * .001f, gangPeds);

        // A single SA exterior zone is mounted. Give its native streamer the
        // current VCS mix in every time slot so an hour boundary is atomic.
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
        if (ms_pOwner == this)
        {
            if (host::DirectsTo(UpdatePopCycleCall, uintptr_t(&UpdatePopCycle)))
                host::Branch(UpdatePopCycleCall, previousCycle, 0xe8);
            if (host::DirectsTo(ScenePathRequest, uintptr_t(&RequestScenePath)))
                host::Branch(ScenePathRequest, RequestModel, 0xe8);
            // The next world must pick its own ped groups, even in the same zone.
            At<int>(StreamZoneType) = -1;
            At<uint16_t>(StreamGangs) = At<uint16_t>(StreamGangCars) = 0;
            ms_pOwner = nullptr;
        }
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
