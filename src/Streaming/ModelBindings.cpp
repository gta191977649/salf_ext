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
                            m_VehicleSlots.emplace(source, std::pair{slot, donor}).second,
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
                Require(manifest.m_Story == eStory::VCS && donor >= 400 && donor <= 611 &&
                            slot >= ExtendedStart && definitions.contains(slot) && definitions.contains(donor) &&
                            m_VehicleSlots.emplace(source, std::pair{slot, donor}).second, "Missing vehicle IDE");
                Require(m_Aliases.emplace(definitions.at(donor) + ".dff", definitions.at(slot) + ".dff").second,
                        "Duplicate vehicle alias");
            }
        }
        for (const auto& [source, binding] : m_VehicleSlots)
        {
            const auto [slot, donor] = binding;
            int role = donor;
            // Some legacy file slots were chosen only for uniqueness. Match
            // the playable chassis instead of inheriting RC, trailer or train logic.
            if (manifest.m_Story == eStory::VCS)
            {
                switch (donor)
                {
                case 501: role = 469; break; // Autogyro
                case 590: role = 452; break; // Speeder
                case 606: role = 473; break; // Jet Ski
                case 607: role = 484; break; // Rio
                case 608: role = 446; break; // Scarab
                }
            }
            else if (donor == 430 && source == 193) // Ghost shares Predator audio.
                role = 452;
            Require(m_VehicleRoles.emplace(slot, role).second, "Duplicate vehicle stream slot");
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
                // The original LCS raster name follows the source model hash.
                std::string hash, icon;
                if (row >> hash >> icon)
                    m_WeaponIcons.emplace(slot, icon);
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
        if (const auto table = manifest.Find("LCS_SECTORS"))
        {
            std::ifstream rows(table->absolute);
            unsigned count;
            Require(!m_BuildingSamplers.empty() && rows >> count && count && count <= 65535,
                    "Invalid LCS sector table");
            // Zero is reserved for IPL pairs and interior-only overlays.
            m_SectorVisibility.resize(count + 1);
            for (unsigned i = 1; i <= count; ++i)
            {
                std::string bits;
                auto& mask = m_SectorVisibility[i];
                Require(rows >> bits && bits.size() == mask.size() && bits.find_first_not_of("01") == std::string::npos,
                        "Invalid LCS observer mask");
                mask = std::bitset<40 * 46>(bits);
            }
            std::set<std::string> seen;
            for (std::string name; rows >> name;)
            {
                auto it = m_BuildingSamplers.find(name);
                Require(it != m_BuildingSamplers.end() && seen.insert(name).second, "Unknown or repeated LCS sector");
                for (auto& sampler : it->second)
                    Require(rows >> sampler.sectorMask && sampler.sectorMask <= count, "Invalid LCS material sector");
            }
            Require(rows.eof() && seen.size() == m_BuildingSamplers.size(), "Incomplete LCS sector bindings");
        }
        std::sort(m_PlacementSources.begin(), m_PlacementSources.end());
        for (size_t i = 1; i < m_PlacementSources.size(); ++i)
            Require(m_PlacementSources[i - 1].first != m_PlacementSources[i].first, "Duplicate placement slot");
        Require(!m_Models.empty(), "Missing script model bindings");
    }
    int CModelBindings::VehicleRole(int model) const
    {
        const auto it = m_VehicleRoles.find(model);
        return it == m_VehicleRoles.end() ? model : it->second;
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
