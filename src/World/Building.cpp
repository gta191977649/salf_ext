#include "World/Building.h"
#include "Installer/VehicleColours.h"
#include "Platform/SA/Addresses.h"
#include "Debug/DebugLog.h"
#include "World/World.h"
#include "Core/FileMgr.h"
#include <cctype>

namespace stories
{
    void CBuilding::Initialise(std::ostream& log)
    {
        std::ifstream models(fs::path(rootDir) / "data/maps/empire.dat");
        int type = 0, scale = 0, damage = 0;
        for (int i = 0; i < int(m_EmpireModels.size()); ++i)
        {
            auto& entry = m_EmpireModels[i];
            models >> type >> scale >> damage >> entry.model >> entry.group;
            Require(models && type == i / 6 + 1 && scale == i % 3 + 1 && damage == i % 6 / 3 && entry.model > 0 &&
                        unsigned(entry.group) < m_Groups.size(),
                    "invalid empire model");
        }
        std::ifstream in(fs::path(rootDir) / "data/maps/buildings.dat");
        if (!in)
            return;
        m_Swaps.clear();
        for (auto& entries : m_Groups)
            entries.clear();
        for (int i = 0; i < 180; ++i)
        {
            tPlacement s{};
            in >> s.hash >> s.state >> s.entity >> s.model >> s.group;
            for (auto& v : s.axis)
                in >> v.x >> v.y >> v.z;
            Require(in && s.group >= -1 && s.group < int(m_Groups.size()) && unsigned(s.entity) < 6858,
                    "invalid building swap");
            m_Swaps.push_back(s);
        }
        int group;
        tPoint p{};
        unsigned count = 0;
        while (in >> group >> p.type >> p.subgroup >> p.letter >> p.translation.x >> p.translation.y >>
               p.translation.z >> p.angle)
        {
            Require(unsigned(group) < m_Groups.size() && unsigned(p.letter) < 128, "invalid building point");
            m_Groups[group].push_back(p);
            ++count;
        }
        Require(in.eof() && count == 1239, "incomplete building data");
        log << "BUILDINGS swaps=" << m_Swaps.size() << " points=" << count << "\n";
    }

    void CBuilding::RemoveEmpireModel(CWorld& world, int site)
    {
        auto it = m_Exteriors.find(site);
        if (it == m_Exteriors.end())
            return;
        const auto object = it->second.entity;
        if (world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_OBJECT_EXIST, object))
            world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_OBJECT, object);
        m_Exteriors.erase(it);
    }

    int CBuilding::SetEmpireModel(CWorld& world, int site, int type, int scale, bool damaged, CVector point,
                                  float angle)
    {
        constexpr int buildingTag = 0x800000;
        if (type < 1 || type > 6 || scale < 1 || scale > 3)
        {
            RemoveEmpireModel(world, site);
            return -1;
        }
        // The script retains a tagged building reference, independent of
        // streamed interior swaps. Resolve it only after SA creates the model.
        const auto& spec = m_EmpireModels[(type - 1) * 6 + (damaged ? 3 : 0) + scale - 1];
        auto& engine = world.m_ScriptEngine;
        auto it = m_Exteriors.find(site);
        if (it != m_Exteriors.end() && it->second.model == spec.model &&
            engine.ExecuteCommand(sa::COMMAND_DOES_OBJECT_EXIST, it->second.entity))
            return it->second.entity | buildingTag;
        const int model = world.m_ModelInfo.GetModelId(spec.model);
        if (model < 0)
            return -1;
        if (!engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model))
        {
            engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, model);
            return -1;
        }
        RemoveEmpireModel(world, site);
        engine.ExecuteCommand(sa::COMMAND_CREATE_OBJECT_NO_OFFSET, model, point.x, point.y, point.z,
                              sa::tScriptOutput{0});
        const int object = engine.GetResult();
        engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, model);
        if (object < 0 || !engine.ExecuteCommand(sa::COMMAND_DOES_OBJECT_EXIST, object))
            return -1;
        debug::CDebugLog::Created("Empire building");
        engine.ExecuteCommand(sa::COMMAND_SET_OBJECT_AREA_VISIBLE, object, 0);
        engine.ExecuteCommand(sa::COMMAND_SET_OBJECT_HEADING, object, angle * 57.2957795f);
        engine.ExecuteCommand(sa::COMMAND_FREEZE_OBJECT_POSITION, object, 1);
        auto& entry = m_Exteriors[site];
        entry.entity = object;
        entry.model = spec.model;
        entry.group = spec.group;
        entry.axis[0] = {std::cos(angle), std::sin(angle), 0.f};
        entry.axis[1] = {-std::sin(angle), std::cos(angle), 0.f};
        entry.axis[2] = {0.f, 0.f, 1.f};
        entry.axis[3] = point;
        return object | buildingTag;
    }

    bool CBuilding::ProcessCommand(const scm::tScriptCommand& d, const std::map<u32, int>& states)
    {
        const auto& a = d.args;
        const auto key = u32(a.at(0).AsInt());
        if (m_Swaps.empty() || !a.back().ptr)
            return false;
        // 0x23D158 selects the first entry matching the key, then 0x21B8D8
        // tags the pool index. The active state may change after the lookup.
        constexpr int tagged = 0x1000000;
        if (d.operation == scm::eOperation::GetEmpireFromBuilding)
        {
            auto it = std::find_if(m_Swaps.begin(), m_Swaps.end(), [key](const auto& s) { return s.hash == key; });
            a[1].Set(it == m_Swaps.end() ? -1 : it->entity | tagged);
            return true;
        }
        auto interior =
            std::find_if(m_Swaps.begin(), m_Swaps.end(),
                         [&](const auto& s)
                         {
                             auto it = states.find(s.hash);
                             return u32(s.entity | tagged) == key && it != states.end() && it->second == s.state;
                         });
        const auto* active = interior == m_Swaps.end() ? nullptr : &*interior;
        if (!active && (key & 0x800000))
            for (const auto& [site, exterior] : m_Exteriors)
                if (u32(exterior.entity | 0x800000) == key)
                {
                    active = &exterior;
                    break;
                }
        if (!active)
            return false;
        const bool query = d.operation == scm::eOperation::UnknownEmpireCommand6726 ||
                           d.operation == scm::eOperation::UnknownEmpireCommand9726;
        const bool grouped = d.operation == scm::eOperation::UnknownEmpireCommand9726 ||
                             d.operation == scm::eOperation::UnknownEmpireCommand83f8;
        const auto type = a.at(1).AsInt();
        int index = query ? 0 : a.at(2).AsInt(), count = 0;
        const int subgroup = grouped ? a.at(query ? 2 : 3).AsInt() : -1;
        const auto& label = a.at(grouped ? (query ? 3 : 4) : 0).val.str;
        if (grouped && label.empty())
            return false;
        if (active->group >= 0)
            for (const auto& p : m_Groups[active->group])
            {
                if (p.type != type || (subgroup >= 0 && p.subgroup != subgroup) ||
                    (grouped && std::tolower(p.letter) != std::tolower(static_cast<unsigned char>(label.front()))))
                    continue;
                if (count++ != index || query)
                    continue;
                const auto& m = active->axis;
                const auto v = m[3] + m[0] * p.translation.x + m[1] * p.translation.y + m[2] * p.translation.z;
                const auto start = grouped ? 5 : 3;
                a[start].Set(scm::SCRIPT_VAR::FromFloat(v.x));
                a[start + 1].Set(scm::SCRIPT_VAR::FromFloat(v.y));
                a[start + 2].Set(scm::SCRIPT_VAR::FromFloat(v.z));
                a[start + 3].Set(scm::SCRIPT_VAR::FromFloat(m[1].Heading() - p.angle * 57.2957795f));
                return true;
            }
        if (!query)
            return false;
        a.back().Set(count);
        return true;
    }
} // namespace stories

namespace stories
{
    void CBuilding::BindBuildings(const fs::path& root, std::ostream& log)
    {
        using namespace sa::addr;
        std::ifstream input(root / "data/maps/bindings.tsv");
        std::map<int, std::pair<int, int>> variants;
        std::set<int> physical;
        std::string kind, value;
        int slot, model;
        while (input >> kind >> slot >> value >> model)
        {
            Require(model > 0 && model < 20000, "Invalid LCS building ID");
            if (kind == "swap")
                Require(variants.emplace(model, std::pair{slot, std::stoi(value)}).second,
                        "Duplicate LCS variant");
            else
            {
                Require(kind == "building" && physical.insert(model).second &&
                            m_BuildingModels.emplace(u32(std::stoul(value, nullptr, 16)), model).second,
                        "Invalid LCS physical building");
            }
        }
        Require(input.eof() && !variants.empty() && !physical.empty(), "Missing LCS buildings");
        auto pool = *reinterpret_cast<u8**>(BuildingPool);
        Require(pool, "Missing SA building pool");
        const auto base = *reinterpret_cast<u8**>(pool);
        const auto status = *reinterpret_cast<const u8**>(pool + PoolFlags);
        const auto count = *reinterpret_cast<const int*>(pool + PoolCapacity);
        Require(base && status && count > 0 && count < 500000, "Invalid SA building pool");
        for (int i = 0; i < count; ++i)
        {
            if (status[i] & 0x80)
                continue;
            auto item = base + i * BuildingStride;
            const int id = *reinterpret_cast<const uint16_t*>(item + EntityModelOffset);
            if (physical.contains(id))
                m_Buildings.push_back(item);
            if (auto it = variants.find(id); it != variants.end())
            {
                const auto [group, state] = it->second;
                m_Variants[group].push_back({state, item, u8(item[EntityFlagsOffset] & 0x81)});
                variants.erase(it);
            }
        }
        Require(variants.empty() && !m_Buildings.empty(), "Missing LCS IPL building");
        for (const auto& [group, entries] : m_Variants)
            SwapBuildings(group, 0);
        log << "BUILDINGS physical=" << m_Buildings.size() << " groups=" << m_Variants.size() << "\n"
            << std::flush;
    }

    void CBuilding::SwapBuildings(int group, int state)
    {
        Require(group >= 0 && group < 128 && state >= 0 && state <= 255, "Invalid LCS swap state");
        m_SwapStates[group] = state;
        if (const auto it = m_Variants.find(group); it != m_Variants.end())
            for (const auto& entry : it->second)
            {
                auto& flags = entry.building[sa::addr::EntityFlagsOffset];
                flags = (flags & ~0x81u) | (entry.state == state ? entry.flags : 0);
            }
    }

    bool CBuilding::ProcessCommand(const scm::tScriptCommand& command, scm::CTheScripts& scripts)
    {
        using namespace sa::addr;
        const auto& args = command.args;
        if (command.operation == scm::eOperation::SwapBuildings)
        {
            SwapBuildings(args[0].AsInt(), args[1].AsInt());
            return true;
        }
        auto resolve = [&](int index)
        {
            const auto& name = scripts.m_VM.m_Image.GetModelName(index);
            return m_BuildingModels.at(install::ModelKey(name));
        };
        const bool visibility = command.operation == scm::eOperation::SetClosestObjectVisibility;
        const int from = resolve(args[4].AsInt());
        const int to = visibility ? args[5].AsInt() : resolve(args[5].AsInt());
        const CVector point{args[0].AsFloat(), args[1].AsFloat(), args[2].AsFloat()};
        const float range = args[3].AsFloat();
        float best = 2.f * range;
        u8* building = nullptr;
        for (auto item : m_Buildings)
        {
            if (*reinterpret_cast<uint16_t*>(item + EntityModelOffset) != from)
                continue;
            const auto matrix = *reinterpret_cast<const u8* const*>(item + 0x14);
            CVector pos;
            std::memcpy(&pos, matrix ? matrix + 0x30 : item + 4, sizeof(pos));
            const auto delta = pos - point;
            const auto distance = delta.GetLength();
            if (delta.x * delta.x + delta.y * delta.y <= range * range && distance < best)
            {
                building = item;
                best = distance;
            }
        }
        if (visibility)
        {
            if (building)
            {
                auto& flags = building[EntityFlagsOffset];
                flags = (flags & ~0x80u) | (to ? 0x80u : 0u);
            }
            scripts.m_Log << "BUILDING model=" << from << " visible=" << to << " found=" << bool(building) << "\n";
            return true;
        }
        // The source command is a spatial request with no output when the old model is absent.
        if (building)
        {
            reinterpret_cast<void(__thiscall*)(void*, int)>(ReplaceBuildingModel)(building, to);
            Require(*reinterpret_cast<uint16_t*>(building + EntityModelOffset) == to, "SA building swap failed");
        }
        scripts.m_Log << "BUILDING from=" << from << " to=" << to << " replaced=" << bool(building) << "\n";
        return true;
    }
} // namespace stories
