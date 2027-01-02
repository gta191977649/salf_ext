#include "Core/GameResources.h"
#include "World/TheZones.h"
#include "World/World.h"
#include "Core/FileMgr.h"

namespace stories
{
    using namespace sa::addr;

    bool CTheZones::tZone::Contains(CVector p) const
    {
        return min.x <= p.x && p.x <= max.x && min.y <= p.y && p.y <= max.y && min.z <= p.z && p.z <= max.z;
    }

    tTrafficData::tRecord CTheZones::PopulationAt(CVector p, int hour) const
    {
        const auto& zone = Info(p);
        if (m_bExplicitLevels)
        {
            // LCS builds the thresholds from SCM rather than loading VCS
            // zone records. Keep the two boat classes separate from cars.
            const auto it = m_Densities.find(zone.name);
            if (it == m_Densities.end())
                return {};
            const auto& mix = it->second[hour >= 5 && hour < 19];
            tTrafficData::tRecord info{};
            info[0] = uint16_t(mix.cars.total);
            std::copy(mix.civilian.begin(), mix.civilian.end(), info.begin() + 1);
            std::copy(mix.boats.begin(), mix.boats.end(), info.begin() + 10);
            std::copy(mix.cars.gangs.begin(), mix.cars.gangs.end(), info.begin() + 14);
            info[23] = uint16_t(mix.cars.police);
            info[24] = uint16_t(mix.peds.total);
            std::copy(mix.peds.gangs.begin(), mix.peds.gangs.end(), info.begin() + 25);
            info[34] = uint16_t(mix.peds.police);
            info[35] = uint16_t(mix.group);
            return info;
        }
        const auto& records = zone.population;
        return tTrafficData::PopulationAt(m_Records[records[1]], m_Records[records[0]], hour);
    }

    void CTheZones::Initialise(std::ostream& log, const tTrafficData& data)
    {
        std::ifstream zones(ResourcePath("INFO_ZONE"));
        tZone z{};
        while (zones >> z.name >> z.type >> z.min.x >> z.min.y >> z.min.z >> z.max.x >> z.max.y >> z.max.z >>
               z.level)
        {
            Require(z.name.size() <= 8 && z.Contains(z.min), "invalid zone");
            if (z.type != 2)
                m_Zones.push_back(z);
        }
        m_Records = data.records;
        for (const auto& info : data.zones)
        {
            tZone area{};
            area.name.assign(info.name, std::find(info.name, info.name + 8, '\0'));
            area.min = {info.min[0], info.min[1], info.min[2]};
            area.max = {info.max[0], info.max[1], info.max[2]};
            area.type = info.type;
            area.level = info.level;
            area.population = {info.night, info.day};
            m_Zones.push_back(std::move(area));
        }
        std::ifstream levels(ResourcePath("MAP_ZONE"));
        while (levels >> z.name >> z.type >> z.min.x >> z.min.y >> z.min.z >> z.max.x >> z.max.y >> z.max.z >>
               z.level)
        {
            Require(z.type == 3 && z.level >= 0 && z.level <= 5 && z.Contains(z.min), "invalid map zone");
            m_LevelZones.push_back(z);
        }
        Require(levels.eof() && m_LevelZones.size() == 68 && m_LevelZones.front().level == 0, "invalid level map");
        std::ifstream sites(ResourcePath("EMPIRE"));
        tSite site{};
        while (sites >> site.pos.x >> site.pos.y >> site.pos.z >> site.radians)
            m_Sites.push_back(site);
        Require(zones.eof() && m_Zones.size() == 185 && sites.eof() && m_Sites.size() == 30,
                "invalid world tables");
        log << "ZONES loaded=" << m_Zones.size() << " sites=" << m_Sites.size() << "\n";
        BindGangs();
    }

    void CTheZones::BindGangs()
    {
        std::memcpy(m_SavedGangs.data(), reinterpret_cast<void*>(GangInfo), sizeof(m_SavedGangs));
        std::memcpy(m_SavedCops.data(), reinterpret_cast<void*>(GangAttackWithCops), sizeof(m_SavedCops));
        m_bBound = true;
    }

    bool CTheZones::ApplyGangWeapons(int gang, int first, int second, bool liberty)
    {
        const auto action = liberty ? CWeapon::FromLiberty : CWeapon::ToNative;
        const int a = action(first), b = action(second);
        if (a < 0 || b < 0)
            return false;
        auto& group = m_Gangs.at(gang);
        group.weapons[0] = first;
        group.weapons[1] = second;
        auto slots = reinterpret_cast<int*>(GangInfo) + gang * 4;
        slots[1] = a;
        slots[2] = b;
        slots[3] = 0;
        return true;
    }

    CTheZones::~CTheZones()
    {
        if (!m_bBound)
            return;
        std::memcpy(reinterpret_cast<void*>(GangInfo), m_SavedGangs.data(), sizeof(m_SavedGangs));
        std::memcpy(reinterpret_cast<void*>(GangAttackWithCops), m_SavedCops.data(), sizeof(m_SavedCops));
        if (!m_AreaLabels.empty())
            DisplayAreaLabel(false);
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
        if (m_bExplicitLevels)
        {
            for (const auto& zone : m_LevelZones)
                if (zone.Contains(p))
                    return zone.level;
            return 0;
        }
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
        return world.m_Buildings.SetEmpireModel(world, index, site.type, site.scale, site.damaged, site.pos,
                                                site.radians);
    }

    void CTheZones::DisplayAreaLabel(bool enabled) const
    {
        // CHud retains two additional pointers through the fade. Release
        // them before the title's strings disappear or a hidden fade stalls.
        if (!enabled || !m_pAreaLabel)
        {
            *reinterpret_cast<const char**>(HudZoneToPrint) = nullptr;
            *reinterpret_cast<const char**>(HudLastZone) = nullptr;
            *reinterpret_cast<int*>(HudZoneState) = 0;
        }
        reinterpret_cast<void(__cdecl*)(const char*, bool)>(sa::addr::SetZoneName)(
            enabled ? m_pAreaLabel : nullptr, true);
    }

    const char* CTheZones::AreaLabelAt(const CWorld& world, CVector pos)
    {
        // SA 1.0 US CTheZones::FindSmallestZoneForPosition (0x572360)
        // compares the horizontal spans of containing navigation boxes.
        // Keep Stories' floating-point boundaries and local navigation zones.
        const auto& labels = world.m_CutsceneMgr.m_GameText;
        const std::string* name = nullptr;
        float smallest = 0.f;
        for (const auto& zone : m_Zones)
        {
            if (zone.type == 2 || !zone.Contains(pos))
                continue;
            const float size = (zone.max.x - zone.min.x) + (zone.max.y - zone.min.y);
            if (name && size >= smallest)
                continue;
            const auto it = labels.find(zone.name);
            if (it != labels.end() && !it->second.empty())
            {
                name = &it->second;
                smallest = size;
            }
        }
        // Mission text reloads replace the GXT map. SA compares pointers,
        // so identical names across adjoining boxes must share storage.
        return name ? m_AreaLabels.insert(*name).first->c_str() : nullptr;
    }

    void CTheZones::ProcessPlaceName(const CWorld& world, CVector pos)
    {
        if (!world.m_Player.m_bSpawned || !world.m_bControlReady || world.m_bHudHidden ||
            world.m_nHiddenHudOwner || world.m_Hud.m_HiddenBy[CHud::AreaName] ||
            world.m_CutsceneMgr.m_bPlaying || !world.CanSeeOutside())
            return;
        // Give SET_AREA_NAME priority until CHud has seen its explicit label.
        if (m_pAreaLabel && *reinterpret_cast<const char**>(HudLastZone) != m_pAreaLabel)
            return;
        m_pAreaLabel = nullptr;
        reinterpret_cast<void(__cdecl*)(const char*, bool)>(SetZoneName)(AreaLabelAt(world, pos), false);
    }

    void CTheZones::Update(CWorld& world, CVector pos)
    {
        m_nLevel = Level(pos);
        if (!world.CanSeeOutside())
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

    bool CTheZones::ProcessCommand(CWorld& world, scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        auto& a = d.args;
        const int h = a.empty() ? 0 : a[0].AsInt();
        auto I = [&](int i) { return a.at(i).AsInt(); };
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        auto test = [&](bool b) { t.UpdateCompareFlag(b, d.neg); };
        switch (d.operation)
        {
        case scm::eOperation::UnknownCommand8258:
        {
            // 0x1860C8 updates the three unlock flags queried by 0x2FA2C0.
            // The fourth selector copies the progress denominator, not a bit.
            if (unsigned(h) < m_Stats.unlocks.size())
                m_Stats.unlocks[h] = I(1) != 0;
            else if (h == 3 && I(1))
            {
                auto& engine = world.m_ScriptEngine;
                engine.ExecuteCommand(sa::COMMAND_GET_FLOAT_STAT, 1, sa::tScriptOutput{0});
                engine.ExecuteCommand(sa::COMMAND_SET_FLOAT_STAT, 0, engine.GetFloatResult(0));
            }
            else if (h != 3)
                return false;
            break;
        }
        case scm::eOperation::SetGangPedModels:
        case scm::eOperation::SetGangCarModel:
        case scm::eOperation::SetGangAttackPlayerWithCops:
        case scm::eOperation::SetGang:
        case scm::eOperation::UnknownGangSetCommand2891:
        case scm::eOperation::UnknownGangSetCommand6393:
        case scm::eOperation::UnknownGangSetCommand9365:
        case scm::eOperation::SetGangEmpireBuildingColour:
        {
            if (unsigned(h) >= m_Gangs.size())
                return false;
            auto& gang = m_Gangs[h];
            switch (d.operation)
            {
            case scm::eOperation::SetGangPedModels:
                gang.model[0] = I(1);
                gang.model[1] = I(2);
                break;
            case scm::eOperation::SetGangCarModel:
                gang.car = I(1);
                break;
            case scm::eOperation::SetGangAttackPlayerWithCops:
                reinterpret_cast<u8*>(GangAttackWithCops)[h] = I(1) != 0;
                break;
            case scm::eOperation::SetGang:
                return ApplyGangWeapons(h, I(1), I(2), false);
            case scm::eOperation::UnknownGangSetCommand2891:
                gang.percent = std::min<int>(u8(I(1)), 100);
                break;
            case scm::eOperation::UnknownGangSetCommand6393:
                gang.values[0] = uint16_t(I(1));
                gang.values[1] = uint16_t(I(2));
                break;
            case scm::eOperation::UnknownGangSetCommand9365:
                gang.ratio = u8(int(F(1) * 100.f));
                break;
            case scm::eOperation::SetGangEmpireBuildingColour:
                m_Colours[h] = {u8(I(1)), u8(I(2)), u8(I(3)), 255};
                break;
            default:
                return false;
            }
            break;
        }
        case scm::eOperation::GetZonePedInfo:
        {
            if (unsigned(I(1)) > 1 || a.size() != 13)
                return false;
            // The PS2 getter subtracts adjacent gang thresholds to recover
            // the original individual weights.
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
            const auto& values = m_Records[match->population[I(1)]];
            a[2].Set(int(values[24]));
            for (unsigned i = 0; i < 9; ++i)
                a[i + 3].Set(int(uint16_t(values[25 + i] - values[i ? 24 + i : 34])));
            a[12].Set(int(values[34]));
            break;
        }
        case scm::eOperation::SetZonePedInfo:
        case scm::eOperation::SetZoneCarInfo:
        case scm::eOperation::SetZoneCivilianCarInfo:
        case scm::eOperation::SetZonePedgroupInfo:
        {
            if (unsigned(I(1)) > 1)
                return false;
            // A named district can be made up of several disconnected volumes.
            for (auto& zone : m_Zones)
            {
                if (zone.type != 2 || zone.name != a[0].val.str)
                    continue;
                auto& data = m_Records[zone.population[I(1)]];
                if (d.operation == scm::eOperation::SetZonePedgroupInfo)
                {
                    if (unsigned(I(2)) >= world.m_PathFind.Data().pedestrians.size())
                        return false;
                    data[35] = uint16_t(I(2));
                }
                else if (d.operation == scm::eOperation::SetZoneCivilianCarInfo)
                {
                    Require(a.size() == 15, "invalid civilian vehicle distribution");
                    uint16_t sum = 0;
                    for (int i = 0; i < 13; ++i)
                        data[1 + i] = sum += uint16_t(I(2 + i));
                }
                else
                {
                    Require(a.size() == 13, "invalid zone population data");
                    const bool ped = d.operation == scm::eOperation::SetZonePedInfo;
                    data[ped ? 24 : 0] = uint16_t(I(2));
                    uint16_t sum = data[ped ? 34 : 23] = uint16_t(I(12));
                    for (int i = 0; i < 9; ++i)
                        data[(ped ? 25 : 14) + i] = sum += uint16_t(I(3 + i));
                }
            }
            break;
        }
        case scm::eOperation::GetNameOfZone:
        case scm::eOperation::GetNameOfInfoZone:
        {
            // SLUS-21590 0x367AC8 reads the district table (+0x0C) for
            // localized names. 0x367BB0 reads the population table (+0x10)
            // whose type-2 labels are used for script comparisons.
            if (a.size() != 4 || !a[3].ptr || a[3].ptr == &world.m_Scripts.m_VM.m_Invalid)
                return false;
            scm::SCRIPT_VAR result;
            result.str = ZoneAt({F(0), F(1), F(2)}, d.operation == scm::eOperation::GetNameOfZone).name;
            a[3].Set(result);
            break;
        }
        case scm::eOperation::IsCharInZone:
        case scm::eOperation::IsPlayerInInfoZone:
        {
            if (!world.IsPedValid(h))
                return false;
            auto p = world.GetPosition(h);
            if (d.operation == scm::eOperation::IsPlayerInInfoZone)
                test(Info(p).name == a[1].val.str);
            else
                test(std::any_of(m_Zones.begin(), m_Zones.end(), [&](const auto& z)
                                 { return z.type == 0 && z.name == a[1].val.str && z.Contains(p); }));
            break;
        }
        case scm::eOperation::IsPlayerInThisLevel:
            test(m_nLevel == h);
            break;
        case scm::eOperation::Is3dCoordInCurrentLevel:
            test(Level({F(0), F(1), F(2)}) == m_nLevel);
            break;
        case scm::eOperation::VcsMarkRoadsBetweenLevels:
            m_Crossings.emplace_back(CVector{std::min(F(0), F(3)), std::min(F(1), F(4)), std::min(F(2), F(5))},
                                     CVector{std::max(F(0), F(3)), std::max(F(1), F(4)), std::max(F(2), F(5))});
            break;
        case scm::eOperation::AllowPlanesToMove:
            m_bAllowPlanes = h != 0;
            break;
        case scm::eOperation::UnknownGenerateCarsSetCommand7421:
            // 430998 tests the flag only on the water branch.
            m_bGenerateBoats = h != 0;
            break;
        case scm::eOperation::Add:
            // SLUS 0x184F80 -> 0x28B000 adds a signed purchase price to the
            // float statistic. ADD_SCORE is responsible for the cash debit.
            m_Stats.weaponSpending += float(h);
            break;
        case scm::eOperation::UnknownCommand6745:
            // SLUS 0x31F430. Slots 0..7 are independent of the radar,
            // mission text and timers. Slot 12 also gates the ammo count.
            if (h < 0 || (h > CHud::VehicleName && h != CHud::Ammo))
                return false;
            if (I(1))
                world.m_Hud.m_HiddenBy[h].reset();
            else
                world.m_Hud.m_HiddenBy[h] = t.m_nOwnerId;
            if (h == CHud::AreaName)
                DisplayAreaLabel(I(1) != 0);
            break;
        case scm::eOperation::SetAreaName:
        {
            const char* name = nullptr;
            if (I(1) > 0)
            {
                auto& labels = world.m_CutsceneMgr.m_Messages;
                const auto& key = a[0].val.str;
                if (auto label = labels.find(key); label != labels.end())
                    name = m_AreaLabels.insert(label->second).first->c_str();
                else if (world.m_Player.m_bSpawned)
                {
                    // Leaving an interior supplies an info zone. Its navigation
                    // polygon holds the localized GXT key for the district.
                    auto pos = world.GetPosition(world.m_Player.m_nActor);
                    if (Info(pos).name == key)
                        name = AreaLabelAt(world, pos);
                }
                if (!name)
                    world.m_Scripts.m_Log << "AREA missing GXT " << key << "\n";
            }
            m_pAreaLabel = name;
            if (!world.m_Hud.m_HiddenBy[CHud::AreaName])
                DisplayAreaLabel(true);
            break;
        }
        case scm::eOperation::AddMoneySpentOnEmpireDevelopment:
            world.m_Player.m_Empire.development += u32(h);
            break;
        case scm::eOperation::AddMoneySpentOnEmpireRepair:
            world.m_Player.m_Empire.repair += u32(h);
            break;
        case scm::eOperation::SetEmpireVisualDamage:
        case scm::eOperation::SetEmpireOwnership:
        case scm::eOperation::SetEmpireType:
        case scm::eOperation::SetEmpireScale:
        case scm::eOperation::SetEmpireCondition:
        case scm::eOperation::SetEmpireState:
        case scm::eOperation::UnknownEmpireGetCommand7418:
        case scm::eOperation::GetEmpireCoords:
        case scm::eOperation::GetEmpireHeading:
        case scm::eOperation::AddSpriteBlipForEmpireBuilding:
        case scm::eOperation::AddSpriteBlipForEmpireBuilding2:
        {
            if (unsigned(h) >= m_Sites.size())
                return false;
            auto& site = m_Sites[h];
            switch (d.operation)
            {
            case scm::eOperation::SetEmpireVisualDamage:
                site.damaged = I(1) != 0;
                break;
            case scm::eOperation::SetEmpireOwnership:
                site.owner = I(1);
                break;
            case scm::eOperation::SetEmpireType:
                site.type = I(1);
                break;
            case scm::eOperation::SetEmpireScale:
                site.scale = I(1);
                break;
            case scm::eOperation::SetEmpireCondition:
                site.condition = I(1);
                break;
            case scm::eOperation::SetEmpireState:
                site.state = I(1);
                break;
            case scm::eOperation::UnknownEmpireGetCommand7418:
                a[1].Set(StreamSite(world, h));
                break;
            case scm::eOperation::GetEmpireCoords:
                a[1].Set(scm::SCRIPT_VAR::FromFloat(site.pos.x));
                a[2].Set(scm::SCRIPT_VAR::FromFloat(site.pos.y));
                a[3].Set(scm::SCRIPT_VAR::FromFloat(site.pos.z));
                break;
            case scm::eOperation::GetEmpireHeading:
                a[1].Set(scm::SCRIPT_VAR::FromFloat(site.radians * 57.295776f));
                break;
            case scm::eOperation::AddSpriteBlipForEmpireBuilding:
            case scm::eOperation::AddSpriteBlipForEmpireBuilding2:
            {
                const int sprite = site.state == 5 ? 31 : site.damaged ? 30 : 29;
                const int slot = world.m_Radar.Resolve(sprite, t, d);
                auto& engine = world.m_ScriptEngine;
                // 049E uses 0x115150 (same as 00C7), 04CB uses 0x114F00 (00C6).
                const auto opcode = d.operation == scm::eOperation::AddSpriteBlipForEmpireBuilding
                                        ? sa::COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_COORD
                                        : sa::COMMAND_ADD_SPRITE_BLIP_FOR_COORD;
                engine.ExecuteCommand(opcode, site.pos.x, site.pos.y, site.pos.z, slot, sa::tScriptOutput{0});
                int id = engine.GetResult();
                if (id == -1)
                    return false;
                world.m_Markers.AddBlip(id, t.m_nOwnerId, nullptr, world.m_nArea, &site.pos);
                a[1].Set(id);
                world.m_Scripts.m_Log << "EMPIRE site=" << h << " sprite=" << sprite << " handle=" << id << "\n";
                break;
            }
            default:
                return false;
            }
            break;
        }
        case scm::eOperation::AddNumberOfExportedCars:
            m_Stats.exported += h;
            break;
        case scm::eOperation::SetTotalNumberOfExportedCars:
            m_Stats.totalExports = h;
            break;
        case scm::eOperation::SetTotalRampagesTo:
            m_Stats.totalRampages = h;
            break;
        case scm::eOperation::SetTotalUniqueJumpsTo:
            m_Stats.totalJumps = h;
            break;
        case scm::eOperation::VcsSetUniqueJumpsFound:
            world.m_Player.m_Driving.uniqueJumps = u32(h);
            break;
        case scm::eOperation::SaveJumpDistance:
        case scm::eOperation::SaveJumpHeight:
        {
            // SLUS 184AC8..184C48 keeps each best result separately.
            auto& stats = world.m_Player.m_Driving;
            auto& best = d.operation == scm::eOperation::SaveJumpDistance ? stats.distance : stats.height;
            best = std::max(best, F(0));
            break;
        }
        case scm::eOperation::SaveJumpFlips:
        case scm::eOperation::SaveJumpRotation:
        case scm::eOperation::SaveJumpType:
        {
            auto& stats = world.m_Player.m_Driving;
            auto& best = d.operation == scm::eOperation::SaveJumpFlips      ? stats.flips
                         : d.operation == scm::eOperation::SaveJumpRotation ? stats.rotation
                                                                            : stats.jumpType;
            best = std::max(best, h);
            break;
        }
        case scm::eOperation::IncrementUniqueJumpsFound:
            ++world.m_Player.m_Driving.uniqueJumps;
            break;
        case scm::eOperation::RegisterPassengerDroppedOffTaxi:
            ++world.m_Player.m_Driving.taxiPassengers;
            break;
        case scm::eOperation::RegisterMoneyMadeTaxi:
            world.m_Player.m_Driving.taxiEarnings += u32(h);
            break;
        case scm::eOperation::GetNumberOfBallonsBurst:
            m_Stats.balloons = uint16_t(h);
            break;
        case scm::eOperation::SetTotalBalloonsTo:
            m_Stats.totalBalloons = uint16_t(h);
            break;
        // SLUS 185548..1855A4 increments separate counters. The SCM
        // applies ownership, money and progress changes independently.
        case scm::eOperation::RegisterEmpireAttackSuccessful:
            ++world.m_Player.m_Empire.attacksWon;
            break;
        case scm::eOperation::RegisterEmpireAttackUnsuccessful:
            ++world.m_Player.m_Empire.attacksLost;
            break;
        case scm::eOperation::RegisterSiteWasDefendedSuccessfully:
            ++world.m_Player.m_Empire.defencesWon;
            break;
        case scm::eOperation::RegisterSiteWasNotDefendedSuccessfully:
            ++world.m_Player.m_Empire.defencesLost;
            break;
        case scm::eOperation::EnableEmpireStats:
            m_Stats.showEmpire = h != 0;
            break;
        case scm::eOperation::SetNumberOfEmpireBusinessSitesOwnedByPlayer:
            if (h < 1 || size_t(h) > m_Stats.businessSites.size() || I(1) < 0 || size_t(I(1)) > m_Sites.size())
                return false;
            m_Stats.businessSites[h - 1] = u8(I(1));
            break;
        case scm::eOperation::SetAmountsEmpireSitesOwned:
            m_Stats.owned = {u8(h), u8(I(1)), u8(I(2)), u8(I(3))};
            break;
        default:
            return false;
        }
        return true;
    }

    void CTheZones::Initialise()
    {
        auto read = [&](const char* file, int type, std::vector<tZone>& zones)
        {
            const auto before = zones.size();
            std::ifstream input(ResourcePath(file));
            std::string key;
            Require(input >> key && key == "zone", "Missing LCS zone header");
            while (input >> key && key != "end")
            {
                auto& z = zones.emplace_back();
                z.name = key;
                Require(
                    input >> z.type >> z.min.x >> z.min.y >> z.min.z >> z.max.x >> z.max.y >> z.max.z >> z.level &&
                        (z.type == type || (type == 0 && z.type == 1)) && key.size() <= 8 && zones.size() <= 1024,
                    "Invalid LCS zone");
            }
            Require(key == "end" && zones.size() > before, "Incomplete LCS zone file");
        };
        read("NAV_ZONE", 0, m_Zones);
        read("INFO_ZONE", 2, m_Zones);
        read("MAP_ZONE", 3, m_LevelZones);
        BindGangs();
        m_bExplicitLevels = true;
        m_nLevel = 0;
    }

    std::vector<unsigned> CTheZones::PoliceReport(CVector p) const
    {
        // SLUS-21423 0x2D46E0 searches default navigation zones child first.
        // The speech table at 0x22C798 only intersects NAVIG.ZON at these two
        // labels. An unmatched district suppresses the entire report.
        const tZone* zone = nullptr;
        for (const auto& z : m_Zones)
            if (z.type == 0 && z.Contains(p) && (!zone || (zone->Contains(z.min) && zone->Contains(z.max))))
                zone = &z;
        if (!zone || (zone->name != "IND_ZON" && zone->name != "COM_ZON"))
            return {};

        // 0x22D378 uses the outer quarters of each axis and global SDT indices.
        std::vector<unsigned> samples{0xF8, 0xFA, 0xF6, 0xCC};
        const auto quarter = (zone->max - zone->min) * .25f;
        if (p.y > zone->max.y - quarter.y)
            samples.push_back(0xE5);
        else if (p.y < zone->min.y + quarter.y)
            samples.push_back(0x11B);
        if (p.x > zone->max.x - quarter.x)
            samples.push_back(0xA3);
        else if (p.x < zone->min.x + quarter.x)
            samples.push_back(0x136);
        else if (samples.size() == 4)
            samples.push_back(0x60);
        samples.push_back(zone->name == "IND_ZON" ? 0xF74 : 0xF75);
        samples.push_back(0xF8);
        return samples;
    }

    bool CTheZones::InZone(const std::string& label, CVector p) const
    {
        for (const auto& z : m_Zones)
            if (z.type != 2 && z.name == label)
                return z.Contains(p);
        throw std::runtime_error("Unknown LCS navigation zone " + label);
    }

    void CTheZones::ProcessCommand(const scm::tScriptCommand& command, std::ostream& log)
    {
        using enum scm::eOperation;
        const auto& args = command.args;
        auto value = [&](size_t n) { return args.at(n).AsInt(); };
        const auto op = command.operation;
        if (op == SetGangPeds || op == SetGangWeapons || op == SetGangCar)
        {
            Require(unsigned(value(0)) < 9, "Invalid LCS gang");
            auto& gang = m_Gangs.at(value(0));
            if (op == SetGangCar)
                gang.car = value(1);
            else if (op == SetGangWeapons)
                Require(ApplyGangWeapons(value(0), value(1), value(2), true), "Unsupported LCS gang weapon");
            else
            {
                gang.model[0] = value(1);
                gang.model[1] = value(2);
            }
            return;
        }
        auto accumulate = [&](auto& thresholds, int start, size_t first)
        {
            for (auto& threshold : thresholds)
                threshold = (start += value(first++));
        };
        unsigned matches = 0;
        const auto& label = args.at(0).val.str;
        for (auto& zone : m_Zones)
        {
            if (zone.type != 2 || label != zone.name)
                continue;
            ++matches;
            auto& population = m_Densities[zone.name][value(1) != 0];
            if (op == ZoneGroup)
                population.group = value(2);
            else if (op == ZoneCivilianCars)
            {
                accumulate(population.civilian, 0, 2);
                accumulate(population.boats, 0, 2 + population.civilian.size());
            }
            else
            {
                Require(op == ZoneCars || op == ZonePeds, "Invalid LCS zone operation");
                auto& density = op == ZoneCars ? population.cars : population.peds;
                density.total = value(2);
                density.police = value(12);
                accumulate(density.gangs, density.police, 3);
            }
        }
        log << "ZONE label=" << label << " day=" << value(1) << " matches=" << matches << "\n";
    }
} // namespace stories
