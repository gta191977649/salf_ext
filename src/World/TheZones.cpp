#include "World/TheZones.h"
#include "World/World.h"
#include "Core/FileMgr.h"

namespace vcs
{
    using namespace sa::addr;

    bool CTheZones::tZone::Contains(CVector p) const
    {
        return min.x <= p.x && p.x <= max.x && min.y <= p.y && p.y <= max.y && min.z <= p.z && p.z <= max.z;
    }

    void CTheZones::Initialise(std::ostream& log)
    {
        std::ifstream zones(fs::path(rootDir) / "data/info.zon");
        tZone z{};
        while (zones >> z.name >> z.type >> z.min.x >> z.min.y >> z.min.z >> z.max.x >> z.max.y >> z.max.z >> z.level)
        {
            Require(z.name.size() <= 8 && z.Contains(z.min), "invalid zone");
            m_Zones.push_back(z);
        }
        std::ifstream levels(fs::path(rootDir) / "data/map.zon");
        while (levels >> z.name >> z.type >> z.min.x >> z.min.y >> z.min.z >> z.max.x >> z.max.y >> z.max.z >> z.level)
        {
            Require(z.type == 3 && z.level >= 0 && z.level <= 5 && z.Contains(z.min), "invalid map zone");
            m_LevelZones.push_back(z);
        }
        Require(levels.eof() && m_LevelZones.size() == 68 && m_LevelZones.front().level == 0, "invalid level map");
        std::ifstream sites(fs::path(rootDir) / "data/empire.dat");
        tSite site{};
        while (sites >> site.pos.x >> site.pos.y >> site.pos.z >> site.radians)
            m_Sites.push_back(site);
        Require(zones.eof() && m_Zones.size() == 185 && sites.eof() && m_Sites.size() == 30, "invalid world tables");
        log << "ZONES loaded=" << m_Zones.size() << " sites=" << m_Sites.size() << "\n";
        std::memcpy(m_SavedGangs.data(), reinterpret_cast<void*>(GangInfo), sizeof(m_SavedGangs));
        std::memcpy(m_SavedCops.data(), reinterpret_cast<void*>(GangAttackWithCops), sizeof(m_SavedCops));
        m_bSavedPlane = *reinterpret_cast<bool*>(PlaneGeneration);
        m_bBound = true;
    }

    CTheZones::~CTheZones()
    {
        if (!m_bBound)
            return;
        std::memcpy(reinterpret_cast<void*>(GangInfo), m_SavedGangs.data(), sizeof(m_SavedGangs));
        std::memcpy(reinterpret_cast<void*>(GangAttackWithCops), m_SavedCops.data(), sizeof(m_SavedCops));
        *reinterpret_cast<bool*>(PlaneGeneration) = m_bSavedPlane;
        if (!m_AreaLabels.empty())
            reinterpret_cast<void(__cdecl*)(const char*, bool)>(SetZoneName)(nullptr, true);
    }

    int CTheZones::PedType(int requested, int model) const
    {
        if (requested >= 4 && requested <= 16)
            return requested;
        for (int i = 0; i < int(m_Gangs.size()); i++)
            if (model >= 0 && (model == m_Gangs[i].model[0] || model == m_Gangs[i].model[1]))
                return 7 + i;
        return 4;
    }

    const CTheZones::tZone& CTheZones::ZoneAt(CVector p, bool info) const
    {
        const tZone* city = nullptr;
        for (auto& zone : m_Zones)
            if ((zone.type == 2) == info)
            {
                if (!city)
                    city = &zone;
                else if (zone.Contains(p))
                    return zone;
            }
        Require(city != nullptr, "missing default zone");
        return *city;
    }

    int CTheZones::Level(CVector p) const
    {
        // SLUS-21590 0x367880. Prefer the currently streamed island in
        // overlapping boxes. Transition boxes (4/5) never force a switch.
        if (!m_LevelZones.front().Contains(p))
            return m_nLevel;
        if (p.z <= -100.f)
            return 3;
        int level = m_nLevel;
        for (const auto& z : m_LevelZones)
            if (z.level >= 1 && z.level <= 3 && z.Contains(p))
            {
                if (z.level == m_nLevel)
                    return m_nLevel;
                level = z.level;
            }
        return level;
    }

    int CTheZones::StreamSite(CWorld& world, int index)
    {
        const auto& site = m_Sites[index];
        return world.m_Buildings.SetEmpireModel(world, index, site.type, site.scale, site.damaged, site.pos, site.radians);
    }

    void CTheZones::Update(CWorld& world, CVector pos)
    {
        m_nLevel = Level(pos);
        if (world.m_nArea)
            return;
        // SLUS-21590 0x2E4E48 uses the detailed variant within a
        // 200-unit square. Keep the same entity across the boundary.
        for (int i = 0; i < int(m_Sites.size()); ++i)
        {
            const auto delta = m_Sites[i].pos - pos;
            const auto distance = std::max(std::abs(delta.x), std::abs(delta.y));
            if (distance <= 200.f)
                StreamSite(world, i);
            else if (distance > 260.f)
                world.m_Buildings.RemoveEmpireModel(world, i);
        }
    }

    bool CTheZones::ProcessCommand(CWorld& world, CRunningScript& t, const tScriptCommand& d)
    {
        auto& a = d.args;
        const int h = a.empty() ? 0 : a[0].AsInt();
        auto I = [&](int i) { return a.at(i).AsInt(); };
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        auto test = [&](bool b) { t.UpdateCompareFlag(b, d.neg); };
        switch (d.op)
        {
        case COMMAND_UNKNOWN_COMMAND_8258:
        {
            // 0x1860C8 updates the three unlock flags queried by 0x2FA2C0.
            // The fourth selector copies the progress denominator, not a bit.
            if (unsigned(h) < m_Stats.unlocks.size())
                m_Stats.unlocks[h] = I(1) != 0;
            else if (h == 3 && I(1))
            {
                auto& engine = world.m_ScriptEngine;
                engine.ExecuteCommand(sa::COMMAND_GET_FLOAT_STAT, 1, tScriptOutput{0});
                engine.ExecuteCommand(sa::COMMAND_SET_FLOAT_STAT, 0, engine.GetFloatResult(0));
            }
            else if (h != 3)
                return false;
            break;
        }
        case COMMAND_SET_GANG_PED_MODELS:
        case COMMAND_SET_GANG_CAR_MODEL:
        case COMMAND_SET_GANG_ATTACK_PLAYER_WITH_COPS:
        case COMMAND_SET_GANG:
        case COMMAND_UNKNOWN_GANG_SET_COMMAND_2891:
        case COMMAND_UNKNOWN_GANG_SET_COMMAND_6393:
        case COMMAND_UNKNOWN_GANG_SET_COMMAND_9365:
        case COMMAND_SET_GANG_EMPIRE_BUILDING_COLOUR:
        {
            if (unsigned(h) >= m_Gangs.size())
                return false;
            auto& gang = m_Gangs[h];
            switch (d.op)
            {
            case COMMAND_SET_GANG_PED_MODELS:
                gang.model[0] = I(1);
                gang.model[1] = I(2);
                break;
            case COMMAND_SET_GANG_CAR_MODEL:
                gang.car = I(1);
                break;
            case COMMAND_SET_GANG_ATTACK_PLAYER_WITH_COPS:
                reinterpret_cast<u8*>(GangAttackWithCops)[h] = I(1) != 0;
                break;
            case COMMAND_SET_GANG:
            {
                const int first = CWeapon::ToNative(I(1)), second = CWeapon::ToNative(I(2));
                if (first < 0 || second < 0)
                    return false;
                auto slots = reinterpret_cast<int*>(GangInfo) + h * 4;
                slots[1] = first;
                slots[2] = second;
                slots[3] = 0;
                break;
            }
            case COMMAND_UNKNOWN_GANG_SET_COMMAND_2891:
                gang.percent = std::min<int>(u8(I(1)), 100);
                break;
            case COMMAND_UNKNOWN_GANG_SET_COMMAND_6393:
                gang.values[0] = uint16_t(I(1));
                gang.values[1] = uint16_t(I(2));
                break;
            case COMMAND_UNKNOWN_GANG_SET_COMMAND_9365:
                gang.ratio = u8(int(F(1) * 100.f));
                break;
            case COMMAND_SET_GANG_EMPIRE_BUILDING_COLOUR:
                m_Colours[h] = {u8(I(1)), u8(I(2)), u8(I(3)), 255};
                break;
            }
            break;
        }
        case COMMAND_GET_ZONE_PED_INFO:
        {
            if (unsigned(I(1)) > 1 || a.size() != 13)
                return false;
            // The PS2 getter subtracts adjacent gang thresholds to recover
            // the original individual weights. We store those weights directly.
            const tZone* match = nullptr;
            for (const auto& zone : m_Zones)
                if (zone.type == 2 && (!match || zone.name == a[0].val.str))
                {
                    match = &zone;
                    if (zone.name == a[0].val.str)
                        break;
                }
            if (!match)
                return false;
            const auto& values = match->population[I(1)].peds;
            for (unsigned i = 0; i < values.size(); ++i)
                a[i + 2].Set(values[i]);
            break;
        }
        case COMMAND_SET_ZONE_PED_INFO:
        case COMMAND_SET_ZONE_CAR_INFO:
        case COMMAND_SET_ZONE_CIVILIAN_CAR_INFO:
        case COMMAND_SET_ZONE_PEDGROUP_INFO:
        {
            if (unsigned(I(1)) > 1)
                return false;
            // A named district can be made up of several disconnected volumes.
            for (auto& zone : m_Zones)
            {
                if (zone.type != 2 || zone.name != a[0].val.str)
                    continue;
                auto& data = zone.population[I(1)];
                auto copy = [&](auto& values)
                {
                    Require(a.size() == 2 + values.size(), "invalid zone population data");
                    for (unsigned i = 0; i < values.size(); ++i)
                        values[i] = I(i + 2);
                };
                if (d.op == COMMAND_SET_ZONE_PEDGROUP_INFO)
                    data.group = I(2);
                else if (d.op == COMMAND_SET_ZONE_PED_INFO)
                    copy(data.peds);
                else if (d.op == COMMAND_SET_ZONE_CAR_INFO)
                    copy(data.cars);
                else
                    copy(data.civilian);
            }
            break;
        }
        case COMMAND_GET_NAME_OF_ZONE:
        case COMMAND_GET_NAME_OF_INFO_ZONE:
        {
            SCRIPT_VAR result;
            result.str = ZoneAt({F(0), F(1), F(2)}, d.op == COMMAND_GET_NAME_OF_INFO_ZONE).name;
            a[3].Set(result);
            break;
        }
        case COMMAND_IS_CHAR_IN_ZONE:
        case COMMAND_IS_PLAYER_IN_INFO_ZONE:
        {
            if (!world.IsPedValid(h))
                return false;
            auto p = world.GetPosition(h);
            if (d.op == COMMAND_IS_PLAYER_IN_INFO_ZONE)
                test(Info(p).name == a[1].val.str);
            else
                test(std::any_of(m_Zones.begin(), m_Zones.end(), [&](const auto& z)
                {
                    return z.type == 0 && z.name == a[1].val.str && z.Contains(p);
                }));
            break;
        }
        case COMMAND_IS_PLAYER_IN_THIS_LEVEL:
            test(m_nLevel == h);
            break;
        case COMMAND_IS_3D_COORD_IN_CURRENT_LEVEL:
            test(Level({F(0), F(1), F(2)}) == m_nLevel);
            break;
        case COMMAND_MARK_ROADS_BETWEEN_LEVELS:
            m_Crossings.emplace_back(CVector{std::min(F(0), F(3)), std::min(F(1), F(4)), std::min(F(2), F(5))},
                                     CVector{std::max(F(0), F(3)), std::max(F(1), F(4)), std::max(F(2), F(5))});
            break;
        case COMMAND_ALLOW_PLANES_TO_MOVE:
            *reinterpret_cast<bool*>(PlaneGeneration) = m_bAllowPlanes = h != 0;
            break;
        case COMMAND_UNKNOWN_GENERATE_CARS_SET_COMMAND_7421:
            m_bGenerateCars = h != 0;
            break;
        case COMMAND_ADD:
            // SLUS 0x184F80 -> 0x28B000 adds a signed purchase price to the
            // float statistic. ADD_SCORE is responsible for the cash debit.
            m_Stats.weaponSpending += float(h);
            break;
        case COMMAND_UNKNOWN_COMMAND_6745:
            // HUD element 6 gates the area label at 0x320354. Leave other
            // element ids unbound until their corresponding draw calls are known.
            if (h != 6)
                return false;
            m_bDisplayArea = I(1) != 0;
            reinterpret_cast<void(__cdecl*)(const char*, bool)>(SetZoneName)(m_bDisplayArea ? m_pAreaLabel : nullptr, true);
            break;
        case COMMAND_SET_AREA_NAME:
        {
            const char* name = nullptr;
            if (I(1) > 0)
            {
                auto& labels = world.m_CutsceneMgr.m_Messages;
                auto key = a[0].val.str;
                if (!labels.contains(key) && world.m_Player.m_bSpawned)
                {
                    // Leaving an interior supplies an info zone. Its navigation
                    // polygon holds the localized GXT key for the district.
                    auto pos = world.GetPosition(world.m_Player.m_nActor);
                    if (Info(pos).name == key)
                        for (auto& zone : m_Zones)
                            if (zone.type == 0 && zone.level && zone.Contains(pos) && labels.contains(zone.name))
                                key = zone.name;
                }
                auto label = labels.find(key);
                if (label != labels.end())
                    name = m_AreaLabels.emplace(*label).first->second.c_str();
                else
                    world.m_Scripts.m_Log << "AREA missing GXT " << key << "\n";
            }
            m_pAreaLabel = name;
            if (m_bDisplayArea)
                reinterpret_cast<void(__cdecl*)(const char*, bool)>(SetZoneName)(name, true);
            break;
        }
        case COMMAND_ADD_MONEY_SPENT_ON_EMPIRE_DEVELOPMENT:
            m_Stats.empireDevelopment += u32(h);
            break;
        case COMMAND_ADD_MONEY_SPENT_ON_EMPIRE_REPAIR:
            m_Stats.empireRepair += u32(h);
            break;
        case COMMAND_SET_EMPIRE_VISUAL_DAMAGE:
        case COMMAND_SET_EMPIRE_OWNERSHIP:
        case COMMAND_SET_EMPIRE_TYPE:
        case COMMAND_SET_EMPIRE_SCALE:
        case COMMAND_SET_EMPIRE_CONDITION:
        case COMMAND_SET_EMPIRE_STATE:
        case COMMAND_UNKNOWN_EMPIRE_GET_COMMAND_7418:
        case COMMAND_GET_EMPIRE_COORDS:
        case COMMAND_GET_EMPIRE_HEADING:
        case COMMAND_ADD_SPRITE_BLIP_FOR_EMPIRE_BUILDING:
        case COMMAND_ADD_SPRITE_BLIP_FOR_EMPIRE_BUILDING_2:
        {
            if (unsigned(h) >= m_Sites.size())
                return false;
            auto& site = m_Sites[h];
            switch (d.op)
            {
            case COMMAND_SET_EMPIRE_VISUAL_DAMAGE: site.damaged = I(1) != 0; break;
            case COMMAND_SET_EMPIRE_OWNERSHIP: site.owner = I(1); break;
            case COMMAND_SET_EMPIRE_TYPE: site.type = I(1); break;
            case COMMAND_SET_EMPIRE_SCALE: site.scale = I(1); break;
            case COMMAND_SET_EMPIRE_CONDITION: site.condition = I(1); break;
            case COMMAND_SET_EMPIRE_STATE: site.state = I(1); break;
            case COMMAND_UNKNOWN_EMPIRE_GET_COMMAND_7418:
                a[1].Set(StreamSite(world, h));
                break;
            case COMMAND_GET_EMPIRE_COORDS:
                a[1].Set(SCRIPT_VAR::FromFloat(site.pos.x));
                a[2].Set(SCRIPT_VAR::FromFloat(site.pos.y));
                a[3].Set(SCRIPT_VAR::FromFloat(site.pos.z));
                break;
            case COMMAND_GET_EMPIRE_HEADING:
                a[1].Set(SCRIPT_VAR::FromFloat(site.radians * 57.295776f));
                break;
            case COMMAND_ADD_SPRITE_BLIP_FOR_EMPIRE_BUILDING:
            case COMMAND_ADD_SPRITE_BLIP_FOR_EMPIRE_BUILDING_2:
            {
                const int sprite = site.state == 5 ? 31 : site.damaged ? 30 : 29;
                const int slot = world.m_Radar.Resolve(sprite, t, d);
                auto& engine = world.m_ScriptEngine;
                // 049E uses 0x115150 (same as 00C7), 04CB uses 0x114F00 (00C6).
                const auto opcode = d.op == COMMAND_ADD_SPRITE_BLIP_FOR_EMPIRE_BUILDING ?
                    sa::COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_COORD : sa::COMMAND_ADD_SPRITE_BLIP_FOR_COORD;
                engine.ExecuteCommand(opcode, site.pos.x, site.pos.y, site.pos.z, slot, tScriptOutput{0});
                int id = engine.GetResult();
                if (id == -1)
                    return false;
                world.m_Markers.AddBlip(id, t.m_nOwnerId, nullptr, world.m_nArea, &site.pos);
                a[1].Set(id);
                world.m_Scripts.m_Log << "EMPIRE site=" << h << " sprite=" << sprite << " handle=" << id << "\n";
                break;
            }
            }
            break;
        }
        case COMMAND_ADD_NUMBER_OF_EXPORTED_CARS: m_Stats.exported += h; break;
        case COMMAND_SET_TOTAL_NUMBER_OF_EXPORTED_CARS: m_Stats.totalExports = h; break;
        case COMMAND_SET_TOTAL_RAMPAGES_TO: m_Stats.totalRampages = h; break;
        case COMMAND_SET_TOTAL_UNIQUE_JUMPS_TO: m_Stats.totalJumps = h; break;
        case COMMAND_SET_UNIQUE_JUMPS_FOUND: m_Stats.jumps = h; break;
        case COMMAND_GET_NUMBER_OF_BALLONS_BURST: m_Stats.balloons = uint16_t(h); break;
        case COMMAND_SET_TOTAL_BALLOONS_TO: m_Stats.totalBalloons = uint16_t(h); break;
        case COMMAND_ENABLE_EMPIRE_STATS: m_Stats.showEmpire = h != 0; break;
        case COMMAND_SET_NUMBER_OF_EMPIRE_BUSINESS_SITES_OWNED_BY_PLAYER:
            if (h < 1 || size_t(h) > m_Stats.businessSites.size() || I(1) < 0 || size_t(I(1)) > m_Sites.size())
                return false;
            m_Stats.businessSites[h - 1] = u8(I(1));
            break;
        case COMMAND_SET_AMOUNTS_EMPIRE_SITES_OWNED:
            m_Stats.owned = {u8(h), u8(I(1)), u8(I(2)), u8(I(3))};
            break;
        default: return false;
        }
        return true;
    }
} // namespace vcs
