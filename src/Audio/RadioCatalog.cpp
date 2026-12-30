#include "Audio/RadioCatalog.h"
#include "Audio/StoriesDecoder.h"
#include "Installer/IsoReader.h"
#include "Platform/SA/Host.h"
#include <sstream>

namespace stories
{
    static fs::path RadioFile(const fs::path& original)
    {
        const auto key = install::Lower(original.filename().string());
        if (auto it = host::activeMods.find(key); it != host::activeMods.end())
        {
            const auto& manifest = CGameResources::Active().m_Manifest;
            const auto root = manifest.m_Root.parent_path().parent_path();
            Require(install::IsMemberPath(root, it->second, manifest.m_Story), "Invalid radio override");
            return root / it->second;
        }
        return original;
    }

    void LoadRadioCatalog(CAERadioTrackManager& radio)
    {
        const auto audio = ResourcePath("AUDIO");
        const auto names = install::GxtTable(install::SmallFile(ResourcePath("GAME_TEXT")), "MAIN");
        std::ifstream file(RadioFile(ResourcePath("RADIO")));
        const int off = radio.RadioOff();
        std::string section, line;
        std::array<bool, 53> seen{};
        while (std::getline(file, line))
        {
            if (line.empty() || line.front() == '#')
                continue;
            if (section.empty())
            {
                Require(line == "stations" || line == "off" || line == "news" || line == "zones", "Radio section");
                section = line;
                continue;
            }
            if (line == "end")
            {
                section.clear();
                continue;
            }
            std::replace(line.begin(), line.end(), ',', ' ');
            std::istringstream row(line);
            int id;
            std::string key, name, extra;
            Require(row >> id >> key && id >= 0 && id < int(seen.size()) && !seen[id], "Radio entry");
            seen[id] = true;
            Require((section == "stations" && id < off) || (section == "off" && id == off) ||
                        (section == "zones" && off == 9 && id >= 21 && id <= 29) ||
                        (section == "news" && id >= 33 && id < (off == 9 ? 53 : 47)),
                    "Radio stream ID");
            if (id <= off)
            {
                const auto& label = names.at(key);
                Require(!label.empty() && label.size() < 64, "Radio label");
                radio.m_aLabels[id] = label;
            }
            if (id == off)
            {
                Require(!(row >> extra), "Radio off");
                continue;
            }
            Require(row >> name && !(row >> extra), "Radio path");
            const fs::path relative(name);
            Require(!relative.has_root_path() && name.find(':') == name.npos &&
                        install::Lower(relative.extension().string()) == ".vb",
                    "Radio file type");
            auto path = audio;
            for (const auto& part : relative)
            {
                Require(part != "." && part != "..", "Radio path traversal");
                path /= part;
                Require(!(GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT), "Radio path");
            }
            auto& station = radio.m_aStations[id];
            station.name = relative.stem().string();
            station.path = RadioFile(path);
            const auto size = fs::file_size(station.path);
            Require(size && size <= INT32_MAX && !(size % CStoriesDecoder::Pair), "Invalid stream " + name);
            station.size = u32(size);
        }
        Require(file.eof() && section.empty() &&
                    std::count(seen.begin(), seen.end(), true) == (off == 9 ? 39 : 25),
                "Incomplete radio catalog");
    }
} // namespace stories
