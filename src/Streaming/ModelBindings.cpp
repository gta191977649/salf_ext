#include "Streaming/ModelBindings.h"
namespace stories
{
    void CModelBindings::Load(const CResourceManifest& manifest)
    {
        std::map<int, std::string> definitions;
        for (auto& file : manifest.m_Definitions)
        {
            std::ifstream in(file);
            for (std::string line; std::getline(in, line);)
            {
                std::replace(line.begin(), line.end(), ',', ' ');
                std::istringstream row(line);
                int slot;
                std::string name;
                if (row >> slot >> name)
                {
                    if (slot >= ExtendedStart)
                    {
                        Require(slot < ReservedStart, "Model ID overlaps SALF's reserved range");
                        m_bExtended = true;
                    }
                    // Converted LCS light passes use the SA additive IDE flag.
                    // Their prelight is the light colour, including at night.
                    std::string txd;
                    float distance;
                    unsigned flags;
                    if (manifest.m_Story == eStory::LCS && (row >> txd >> distance >> flags) && (flags & 8))
                        m_AdditiveBuildings.insert(name);
                    auto [it, inserted] = definitions.try_emplace(slot, name);
                    Require(slot < ExtendedStart || inserted, "Duplicate extended model ID");
                }
            }
        }
        if (const auto table = manifest.Find("LCS_VEHICLES"))
        {
            Require(manifest.m_Story == eStory::LCS, "Unexpected LCS vehicle table");
            std::ifstream rows(table->absolute);
            std::set<int> slots;
            for (std::string line; std::getline(rows, line);)
            {
                std::istringstream row(line);
                int source, slot, donor;
                Require((row >> source >> slot >> donor) && (row >> std::ws).eof() && source >= 0 &&
                            slot >= ExtendedStart && slots.insert(slot).second && definitions.contains(slot) &&
                            donor >= 400 && donor <= 611 && definitions.contains(donor) &&
                            m_LibertyVehicles.emplace(source, std::pair{slot, donor}).second,
                        "Invalid LCS vehicle binding " + line);
            }
            Require(rows.eof() && (slots.size() == 75 || slots.size() == 87), "Incomplete LCS vehicle table");
        }
        if (const auto table = manifest.Find("LEGACY_SLOTS"))
        {
            std::ifstream rows(table->absolute);
            std::set<int> used;
            for (std::string line; std::getline(rows, line);)
            {
                std::istringstream row(line);
                int old, slot;
                std::string kind;
                Require(row >> old >> slot >> kind && slot >= ExtendedStart && definitions.contains(slot) &&
                            definitions.contains(old) && used.insert(slot).second &&
                            ((kind == "ped" && old > 0 && old < 300) ||
                             (kind == "weapon" && old >= 320 && old < 400)) &&
                            m_LegacySlots.emplace(old, slot).second, "Invalid legacy model binding " + line);
                if (kind == "weapon")
                    Require(m_Aliases.emplace(definitions.at(old) + ".dff", definitions.at(slot) + ".dff").second,
                            "Duplicate weapon alias");
            }
            Require(rows.eof() && used.size() == 202, "Incomplete VCS ped and weapon bindings");
        }
        // Legacy overrides live under modloader/<mod>/gtavcs, so a donor
        // filename there targets the Stories clump, never the stock SA car.
        if (const auto bases = manifest.Find("VEHICLE_BASES"))
        {
            auto vehicleTable = [](const fs::path& path)
            {
                std::map<int, int> vehicles;
                std::ifstream rows(path);
                int source, slot;
                std::string kind;
                while (rows >> source >> slot >> kind)
                    if (kind == "vehicle")
                        Require(vehicles.emplace(source, slot).second, "Duplicate vehicle in model table");
                return vehicles;
            };
            const auto active = vehicleTable(manifest.Get("MODEL_TABLE").absolute);
            const auto donors = vehicleTable(bases->absolute);
            Require(active.size() == donors.size() && !active.empty(), "Incomplete vehicle bases");
            for (const auto& [source, slot] : active)
            {
                const auto donor = donors.at(source);
                Require(donor >= 400 && donor <= 611 && slot >= ExtendedStart && definitions.contains(slot) &&
                            definitions.contains(donor), "Missing vehicle IDE");
                Require(m_Aliases.emplace(definitions.at(donor) + ".dff", definitions.at(slot) + ".dff").second,
                        "Duplicate vehicle alias");
            }
        }
        std::ifstream in(manifest.Get("MODEL_BINDINGS").absolute);
        for (std::string line; std::getline(in, line);)
        {
            std::istringstream row(line);
            int source, slot;
            std::string kind, old, name;
            Require((row >> kind >> source >> slot >> old >> name) && slot > 0 && slot < ReservedStart &&
                        definitions.contains(slot) && definitions.at(slot) == name && name.size() <= 19 &&
                        (kind == "canonical" || kind == "map" || kind == "object" || kind == "weapon"),
                    "Model binding differs from IDE: " + line);
            if (kind == "weapon")
            {
                Require(manifest.m_Story == eStory::LCS && slot >= ExtendedStart && source > 0 &&
                            m_WeaponModels.emplace(source, slot).second, "Invalid weapon model: " + line);
                continue;
            }
            // Retain every mapped variant, including non-canonical models.
            // Generated LCS aggregates with no source ID remain unbound.
            if (source >= 0)
                m_PlacementSources.emplace_back(slot, source);
            if (kind != "map")
                Require(source >= 0 && (kind == "canonical") == (manifest.m_Story == eStory::VCS) &&
                            m_Models.emplace(source, slot).second,
                        "Ambiguous script model: " + line);
            Require(m_Buildings.insert(name).second, "Duplicate model " + name);
            if (old != name)
                Require(m_Aliases.emplace(old + ".dff", name + ".dff").second, "Duplicate alias " + old);
        }
        if (const auto table = manifest.Find("LCS_SAMPLERS"))
        {
            Require(manifest.m_Story == eStory::LCS, "Unexpected LCS sector samplers");
            std::ifstream rows(table->absolute);
            for (std::string line; std::getline(rows, line);)
            {
                std::istringstream row(line);
                std::string name;
                Require(row >> name && IsBuilding(name), "Unknown LCS sector sampler");
                auto& samplers = m_BuildingSamplers[name];
                Require(samplers.empty(), "Duplicate LCS sector sampler");
                while (row >> std::ws && !row.eof())
                {
                    tBuildingSampler s{};
                    Require(row >> s.k >> s.maximum >> s.clamp && s.k >= -2048 && s.k <= 2047 &&
                                s.maximum <= 6 && s.clamp <= 3 && samplers.size() < 65536,
                            "Invalid LCS texture parameters");
                    samplers.push_back(s);
                }
                Require(!samplers.empty(), "Empty LCS sector sampler");
            }
            Require(rows.eof() && !m_BuildingSamplers.empty(), "Missing LCS sector samplers");
        }
        std::sort(m_PlacementSources.begin(), m_PlacementSources.end());
        for (size_t i = 1; i < m_PlacementSources.size(); ++i)
            Require(m_PlacementSources[i - 1].first != m_PlacementSources[i].first, "Duplicate placement slot");
        Require(!m_Models.empty(), "Missing script model bindings");
    }
    int CModelBindings::LegacySlot(int model) const
    {
        const auto it = m_LegacySlots.find(model);
        return it == m_LegacySlots.end() ? model : it->second;
    }

    int CModelBindings::PlacementSource(int model) const
    {
        const auto pos = std::lower_bound(m_PlacementSources.begin(), m_PlacementSources.end(), std::pair{model, 0});
        return pos != m_PlacementSources.end() && pos->first == model ? pos->second : -1;
    }

    bool CModelBindings::IsBuilding(std::string_view name) const
    {
        return m_Buildings.contains(name);
    }

    bool CModelBindings::IsAdditiveBuilding(std::string_view name) const
    {
        return m_AdditiveBuildings.contains(name);
    }

    std::string CModelBindings::Member(const std::string& key) const
    {
        auto it = m_Aliases.find(key);
        return it == m_Aliases.end() ? key : it->second;
    }
} // namespace stories
