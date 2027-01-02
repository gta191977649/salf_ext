#include "Installer/HostConverter.h"
#include "Installer/ImgArchive.h"
#include "Installer/MissionPack.h"
#include <sstream>

namespace stories::install
{
    namespace
    {
        std::string TextFile(const fs::path& path)
        {
            const auto data = SmallFile(path);
            return std::string(data.begin(), data.end());
        }

        std::string LowerName(std::string s)
        {
            for (auto& c : s)
                if (c >= 'A' && c <= 'Z')
                    c += 32;
            return s;
        }

        std::vector<std::string> ReadLines(const fs::path& path)
        {
            std::istringstream input(TextFile(path));
            std::vector<std::string> result;
            for (std::string s; std::getline(input, s);)
            {
                if (s.ends_with('\r'))
                    s.pop_back();
                result.push_back(std::move(s));
            }
            return result;
        }

        void Replace(std::string& text, const std::string& from, const std::string& to)
        {
            const auto pos = text.find(from);
            Require(pos != std::string::npos && text.find(from, pos + from.size()) == std::string::npos,
                    "Unexpected load list entry " + from);
            text.replace(pos, from.size(), to);
        }
    } // namespace

    CHostConverter::CHostConverter(fs::path host, fs::path output)
        : m_Host(fs::canonical(host)), m_Output(std::move(output))
    {
        const std::set<std::string> omit{"la", "vegas", "sf", "country", "interior"};
        for (const auto& line : ReadLines(m_Host / "data/gta.dat"))
        {
            if (!line.starts_with("IDE "))
                continue;
            auto path = line.substr(4);
            path.erase(path.find_last_not_of(" \t") + 1);
            const auto file = fs::canonical(m_Host / path);
            auto relative = file.lexically_relative(m_Host);
            Require(!relative.empty() && *relative.begin() != "..", "Unexpected host definition");
            if (omit.contains(LowerName(file.parent_path().filename().string())))
                ScanDefinitions(file);
            else
                m_Active.push_back(line);
        }
    }

    void CHostConverter::Write(const fs::path& name, View data)
    {
        Directories(m_Output, name.parent_path());
        Safe(m_Output / name);
        std::ofstream file(m_Output / name, std::ios::binary);
        file.write(reinterpret_cast<const char*>(data.data()), data.size());
        file.close();
        Require(bool(file), "Cannot stage " + name.string());
    }

    void CHostConverter::ScanDefinitions(const fs::path& file)
    {
        for (const auto& line : ReadLines(file))
        {
            auto start = line.find_first_not_of(" \t");
            if (start == std::string::npos || line[start] < '0' || line[start] > '9')
                continue;
            auto pos = line.find_first_not_of("0123456789", start);
            auto comma = line.find_first_not_of(" \t", pos);
            if (comma == std::string::npos || line[comma] != ',')
                continue;
            pos = line.find_first_not_of(" \t", comma + 1);
            if (pos != std::string::npos)
                m_Omit.insert(LowerName(line.substr(pos, line.find_first_of(", \t", pos) - pos)) + ".dff");
        }
    }

    void CHostConverter::Index(const std::string& name)
    {
        auto index = CImgArchive(m_Host / "models" / (name + ".img")).Directory();
        for (size_t at = 16; at < index.size(); at += 32)
        {
            const auto key = LowerName(NameAt(index, at, 24));
            if ((name == "gta_int" && key.ends_with(".col")) || m_Omit.contains(key) || key.ends_with(".ipl") ||
                key.ends_with(".dat") || key.ends_with(".scm") ||
                (key.starts_with("radar") && key.ends_with(".txd") && key[5] >= '0' && key[5] <= '9'))
            {
                memset(index.data() + at, 0, 24);
                memcpy(index.data() + at, "excluded.vcs", 12);
            }
        }
        Write(".install/host/" + name + ".dir", index);
    }

    void CHostConverter::Defaults(bool liberty)
    {
        Index("gta3");
        Index("gta_int");
        auto data = TextFile(m_Host / "data/default.dat");
        for (const std::string name : {"PEDS.IDE", "DEFAULT.IDE", "VEHICLES.IDE"})
        {
            const auto file = "DATA\\" + name;
            Replace(data, file, (liberty ? "UPDATE\\GTALCS\\" : "UPDATE\\GTAVCS\\") + file);
            if (liberty)
                break;
        }
        Write("data/default.dat", AsBytes(data));
    }

    void CHostConverter::Liberty(const fs::path& world)
    {
        Defaults(true);
        const auto lines = ReadLines(world);
        std::string list;
        auto append = [&](std::string_view type)
        {
            for (const auto& line : lines)
                if (line.starts_with(type))
                    list += line + "\r\n";
        };
        append("IMG ");
        list += "IMG UPDATE\\GTALCS\\MODELS\\LCPLAYER.IMG\r\nIMG DATA\\PATHS\\CARREC.IMG\r\nIMG "
                "MODELS\\CUTSCENE.IMG\r\nSPLASH loadsc2\r\n";
        append("IDE ");
        for (const auto& row : m_Active)
            list += row + "\r\n";
        list += "SPLASH loadsc2\r\n";
        append("IPL ");
        list += "SPLASH loadsc4\r\n";
        Write("data/gta_lcs.dat", AsBytes(list));
        for (const auto& file : LibertyPackFiles)
            Write(".install/host/" + LowerName(file.name), file.data);
    }

    void CHostConverter::SpeechLabels(const fs::path& input)
    {
        std::map<std::string, std::string> source, lines;
        for (const auto& row : ReadLines(input / "soldier.tsv"))
        {
            const auto tab = row.find('\t');
            if (tab != std::string::npos)
                source[row.substr(0, tab)] = row.substr(tab + 1);
        }
        const auto script = SmallFile(input / "data/main.scm");
        auto label = [&](size_t at)
        {
            std::string key;
            for (; at < script.size() && key.size() <= 8; ++at)
            {
                const auto c = script[at];
                if (!c)
                    return key;
                if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') && c != '_')
                    break;
                key += char(c);
            }
            return std::string{};
        };
        // Read literal speech and subtitle identifiers without modifying the SCM.
        for (size_t at = 0; at + 10 < script.size(); ++at)
        {
            if (script[at] != 10)
                continue;
            const auto key = label(at + 1);
            const auto pos = at + 2 + key.size();
            if (key.empty() || pos + 4 >= script.size() || script[pos] != 6 || script[pos + 1] ||
                script[pos + 3] != 10)
                continue;
            const auto value = label(pos + 4);
            if (value.empty())
                continue;
            const auto n = key.size();
            if (n >= 4 && key.find('_') == std::string::npos && key[n - 3] >= '0' && key[n - 3] <= '9' &&
                key[n - 2] >= 'A' && key[n - 1] >= 'A' && source.contains(value) && !source.contains(key))
                lines[key] = source.at(value);
            at = pos + 4 + value.size();
        }
        Require(!lines.empty(), "Missing original speech labels");
        std::string rows;
        for (const auto& [key, value] : lines)
            rows += key + "\t" + value + "\r\n";
        Write("text/lines.tsv", AsBytes(rows));
    }

    void CHostConverter::Vice(const fs::path& input)
    {
        const auto index = SmallFile(m_Output / "models/gta3.dir");
        Require(index.size() % 32 == 0, "Invalid VCS model directory");
        for (size_t at = 8; at < index.size(); at += 32)
        {
            const auto name = LowerName(NameAt(index, at, 24));
            if (name.ends_with(".dff"))
                m_Omit.insert(name);
        }
        Defaults(false);
        std::string list;
        for (const std::string name : {"GTA3", "CITY", "BAXTER", "RADAR"})
            list += "IMG UPDATE\\GTAVCS\\MODELS\\" + name + ".IMG\r\n";
        list += "IMG DATA\\PATHS\\CARREC.IMG\r\nIMG MODELS\\CUTSCENE.IMG\r\nSPLASH loadsc2\r\n";
        const std::string baxter = "IDE UPDATE\\GTAVCS\\DATA\\MAPS\\BAXTER.IDE\r\n";
        list += baxter + "IDE UPDATE\\GTAVCS\\DATA\\MAPS\\CITY.IDE\r\n";
        for (const auto& line : m_Active)
            list += line + "\r\n";
        list += "IPL UPDATE\\GTAVCS\\DATA\\BAXTER.ZON\r\nSPLASH loadsc2\r\n";
        const auto placements = ReadLines(input / "placements.lst");
        Require(!placements.empty(), "Missing island placement lists");
        for (auto name : placements)
        {
            Require(name.ends_with(".ipl") &&
                        name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_.") == std::string::npos &&
                        fs::is_regular_file(m_Output / "data/maps" / name),
                    "Invalid placement list");
            for (auto& c : name)
                if (c >= 'a' && c <= 'z')
                    c -= 32;
            list += "IPL UPDATE\\GTAVCS\\DATA\\MAPS\\" + name + "\r\n";
        }
        list += "SPLASH loadsc4\r\n";
        Write("data/gta_vcs.dat", AsBytes(list));
        Replace(list, "IMG MODELS\\CUTSCENE.IMG", "IMG UPDATE\\GTAVCS\\MODELS\\STORY.IMG");
        Replace(list, baxter, baxter + "IDE UPDATE\\GTAVCS\\DATA\\MAPS\\STORY.IDE\r\n");
        Write("data/story.dat", AsBytes(list));
        Write("data/baxter.zon", AsBytes("zone\r\nVCS, 3, -3000, -3000, -500, 3000, 3000, 500, 1, UNUSED\r\n"
                                         "BAXTER, 0, -3000, -3000, -500, 3000, 3000, 500, 1, BAXTER\r\nend\r\n"));
        SpeechLabels(input);
    }
} // namespace stories::install
