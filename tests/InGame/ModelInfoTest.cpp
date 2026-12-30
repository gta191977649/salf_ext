#include "Core/GameResources.h"
#include "Core/Game.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"

namespace stories
{
    namespace
    {
        uint16_t AtomicFlags(unsigned flags)
        {
            unsigned special = 0;
            if (flags & 0x200)
                special = 4;
            if (flags & 0x400)
                special = 5;
            if (flags & 0x800)
                special = 7;
            if (flags & 0x2000)
                special = 1;
            if (flags & 0x4000)
                special = 2;
            return uint16_t(((flags & 12) >> 1) | ((flags & 0xc0) >> 3) | ((flags & 1) << 8) |
                            (flags & 0x200000 ? 0 : 0x40) | (special << 11));
        }

        template <class F> void VisitPlacements(uintptr_t address, F action)
        {
            auto pool = *reinterpret_cast<u8**>(address);
            auto size = *reinterpret_cast<int*>(pool + 8);
            auto flags = *reinterpret_cast<const u8**>(pool + 4);
            auto base = *reinterpret_cast<u8**>(pool);
            Require(size > 0 && size < 500000 && flags && base, "invalid placement pool");
            for (int i = 0; i < size; ++i)
            {
                if (flags[i] & 128)
                    continue;
                auto entity = base + i * 0x38;
                action(entity, *reinterpret_cast<uint16_t*>(entity + 0x22));
            }
        }

        void CheckDefinitions(std::ostream& log)
        {
            Require(memcmp(reinterpret_cast<void*>(sa::addr::ModelTableInstruction), "\x8b\x14\x8d", 3) == 0,
                    "unrecognized model array");
            u8** table = nullptr;
            memcpy(&table, reinterpret_cast<void*>(sa::addr::ModelTableOperand), sizeof(table));
            std::set<int> slots;
            int timed = 0, mismatch = 0, trees = 0, palms = 0, instances = 0, culled = 0;
            for (const auto& file : CGameResources::Active().m_Manifest.m_Definitions)
            {
                if (_stricmp(file.filename().string().c_str(), "baxter.ide") &&
                    _stricmp(file.filename().string().c_str(), "world.ide"))
                    continue;
                std::ifstream in(file);
                Require(bool(in), "missing IDE for test");
                bool time = false;
                for (std::string line; std::getline(in, line);)
                {
                    if (!line.empty() && line.back() == '\r')
                        line.pop_back();
                    if (line.find(',') == std::string::npos)
                    {
                        time = line == "tobj";
                        continue;
                    }
                    std::replace(line.begin(), line.end(), ',', ' ');
                    std::istringstream fields(line);
                    int id, on = 0, off = 0;
                    unsigned flags;
                    float distance;
                    std::string name, txd;
                    Require((fields >> id >> name >> txd >> distance >> flags) &&
                                (!time || (fields >> on >> off)) && id >= 0 && id < CModelBindings::ReservedStart &&
                                (id < CModelBindings::ExtendedStart || host::SupportsExtendedModels()) &&
                                slots.insert(id).second,
                            "invalid probe IDE");
                    auto info = table[id];
                    Require(info != nullptr, "missing model " + name);
                    bool nativeTime = *reinterpret_cast<uintptr_t*>(info) == sa::addr::TimeModelInfoVtable;
                    unsigned actual = *reinterpret_cast<uint16_t*>(info + 0x12) & 0x7d5e;
                    const float nativeDistance = *reinterpret_cast<float*>(info + 0x18);
                    if (actual != AtomicFlags(flags) || time != nativeTime || !std::isfinite(nativeDistance) ||
                        std::abs(nativeDistance - distance) > .01f ||
                        (nativeTime && (info[32] != on || info[33] != off)))
                    {
                        if (++mismatch <= 12)
                            log << "IDE_DIFF " << id << " " << name << " flags=" << actual << "/"
                                << AtomicFlags(flags) << " distance=" << nativeDistance << "/" << distance
                                << " time=" << nativeTime << "/" << time << "\n";
                    }
                    timed += nativeTime;
                    trees += (actual >> 11) == 1;
                    palms += (actual >> 11) == 2;
                }
            }
            auto check = [&](u8* entity, int id)
            {
                if (slots.contains(id))
                {
                    ++instances;
                    culled += (entity[0x1f] & 8) != 0;
                }
            };
            VisitPlacements(sa::addr::BuildingPool, check);
            const int buildings = instances;
            VisitPlacements(sa::addr::DummyPool, check);
            log << "IDE_TEST definitions=" << slots.size() << " timed=" << timed << " trees=" << trees
                << " palms=" << palms << " mismatches=" << mismatch << " buildings=" << buildings
                << " dummies=" << instances - buildings << " culled=" << culled << "\n"
                << std::flush;
        }

        struct tView
        {
            int hour;
            CVector eye, target;
        };
        constexpr tView views[]{
            {12, {-1582, -326, 28}, {-1582, -300, 36}}, {12, {-1582, -274, 28}, {-1582, -300, 36}},
            {12, {-13, -230, 24}, {10, -229, 28}},      {12, {33, -230, 24}, {10, -229, 28}},
            {18, {-554, 1071, 235}, {-554, 1174, 148}}, {19, {-554, 1071, 235}, {-554, 1174, 148}},
            {0, {-554, 1071, 235}, {-554, 1174, 148}},  {5, {-554, 1071, 235}, {-554, 1174, 148}},
            {8, {-554, 1071, 235}, {-554, 1174, 148}},  {23, {-436, 1174, 178}, {-554, 1174, 148}},
            {12, {-436, 1174, 178}, {-554, 1174, 148}}, {21, {237, -931, 69}, {237, -786, 75}},
            {12, {237, -931, 69}, {237, -786, 75}},
        };
    } // namespace

    void CGame::IdeTest(unsigned ms)
    {
        auto& b = *m_pWorld;
        auto& engine = b.m_ScriptEngine;
        if (!m_bWorldStarted)
        {
            m_bWorldStarted = true;
            engine.ExecuteCommand(sa::COMMAND_SET_PLAYER_CONTROL, b.m_Player.m_nPlayer, 0);
            CheckDefinitions(m_Output);
        }
        if (ms < m_nDoorDue)
            return;
        if (m_nDoorIndex == std::size(views))
        {
            m_Output << "IDE_TEST complete frames=" << m_nDoorIndex << " entities=" << m_nMaxEntities
                     << " lods=" << m_nMaxLods << "\n"
                     << std::flush;
            m_bWorldDone = true;
            return;
        }
        auto& v = views[m_nDoorIndex];
        if (!m_nDoorStep)
        {
            engine.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, v.hour, 0);
            b.SelectArea(0, v.eye);
            b.m_Camera.Aim(engine, {v.eye, v.target});
            m_nDoorDue = ms + 1700;
            m_nDoorStep = 1;
            return;
        }
        std::set<int> active;
        VisitPlacements(sa::addr::BuildingPool,
                        [&](u8* entity, int id)
                        {
                            if (*reinterpret_cast<uintptr_t*>(entity + 0x18))
                                active.insert(id);
                        });
        const auto frame = 670000 + unsigned(m_nDoorIndex);
        VcsSnapshot(frame);
        m_Output << "IDE_FRAME frame=" << frame << " hour=" << int(*reinterpret_cast<u8*>(sa::addr::ClockHours))
                 << " active=";
        for (auto slot : active)
            m_Output << slot << ",";
        m_Output << "\n" << std::flush;
        m_nDoorStep = 0;
        ++m_nDoorIndex;
        m_nDoorDue = ms + 180;
    }
} // namespace stories
