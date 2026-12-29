#include "World/Building.h"
#include "Game/VCS/ScriptCommands.h"
#include "Debug/DebugLog.h"
#include "World/World.h"
#include "Core/FileMgr.h"
#include <cctype>

namespace stories
{
    using enum stories::vcs::eScriptCommands;
    void CBuilding::Initialise(std::ostream& log)
    {
        std::ifstream models(fs::path(rootDir) / "data/maps/empire.dat");
        int type = 0, scale = 0, damage = 0;
        for (int i = 0; i < int(m_EmpireModels.size()); ++i)
        {
            auto& entry = m_EmpireModels[i];
            models >> type >> scale >> damage >> entry.model >> entry.group;
            Require(models && type == i / 6 + 1 && scale == i % 3 + 1 && damage == i % 6 / 3 &&
                    entry.model > 0 && unsigned(entry.group) < m_Groups.size(), "invalid empire model");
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

    int CBuilding::SetEmpireModel(CWorld& world, int site, int type, int scale, bool damaged, CVector point, float angle)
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
        engine.ExecuteCommand(sa::COMMAND_CREATE_OBJECT_NO_OFFSET, model, point.x, point.y, point.z, sa::tScriptOutput{0});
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
        if (d.op == COMMAND_GET_EMPIRE_FROM_BUILDING)
        {
            auto it = std::find_if(m_Swaps.begin(), m_Swaps.end(), [key](const auto& s) { return s.hash == key; });
            a[1].Set(it == m_Swaps.end() ? -1 : it->entity | tagged);
            return true;
        }
        auto interior = std::find_if(m_Swaps.begin(), m_Swaps.end(), [&](const auto& s)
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
        const bool query = d.op == COMMAND_UNKNOWN_EMPIRE_COMMAND_6726 || d.op == COMMAND_UNKNOWN_EMPIRE_COMMAND_9726;
        const bool grouped = d.op == COMMAND_UNKNOWN_EMPIRE_COMMAND_9726 || d.op == COMMAND_UNKNOWN_EMPIRE_COMMAND_83F8;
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
