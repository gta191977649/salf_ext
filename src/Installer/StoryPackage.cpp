#include "Installer/StoryPackage.h"
#include "Installer/StoryNames.h"
#include "Installer/StoryArchive.h"
#include "Installer/StoryLights.h"
#include "Installer/WorldArchive.h"
#include "Installer/LibertyVehicles.h"
#include "Installer/StorySlots.h"
#include <algorithm>
#include <cctype>
#include <iomanip>

namespace stories::install::package
{
    std::string Lower(std::string value)
    {
        for (auto& c : value)
            c = char(std::tolower((unsigned char)c));
        return value;
    }
    std::string Upper(std::string value)
    {
        for (auto& c : value)
            c = char(std::toupper((unsigned char)c));
        return value;
    }
    fs::path Resource(const fs::path& root, const fs::path& work, const std::string& path)
    {
        fs::path file(path);
        Require(!file.has_root_path() && path.find("..") == path.npos, "Invalid manifest path");
        const auto prefix = "UPDATE\\" + Upper(root.filename().string()) + "\\";
        if (Upper(path).starts_with(prefix))
        {
            auto rel = Lower(path.substr(prefix.size()));
            Require(!fs::path(rel).has_root_path(), "Invalid package path");
            return fs::exists(work / rel) ? work / rel : root / rel;
        }
        return root.parent_path().parent_path() / file;
    }
    Rows Read(const fs::path& file)
    {
        Safe(file);
        std::ifstream input(file);
        Rows rows;
        for (std::string line; std::getline(input, line);)
            rows.push_back(line);
        Require(input.eof(), "Cannot read " + file.string());
        return rows;
    }
    void Write(const fs::path& file, const Rows& rows)
    {
        Safe(file);
        std::ofstream out(file);
        for (auto& line : rows)
            out << line << '\n';
        out.close();
        Require(bool(out), "Cannot publish " + file.string());
    }
    void WriteBinary(const fs::path& file, View bytes)
    {
        Safe(file);
        std::ofstream out(file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        out.close();
        Require(bool(out), "Cannot publish " + file.string());
    }
    Rows Fields(std::string line)
    {
        if (auto n = line.find('#'); n != std::string::npos)
            line.resize(n);
        std::replace(line.begin(), line.end(), ',', ' ');
        std::istringstream input(line);
        Rows fields;
        for (std::string key; input >> key;)
            fields.push_back(key);
        return fields;
    }
    bool Digits(std::string_view value)
    {
        return !value.empty() && value.find_first_not_of("0123456789") == value.npos;
    }
    std::string Join(const Rows& fields, const std::string& sep)
    {
        std::string text;
        for (auto& item : fields)
        {
            if (!text.empty())
                text += sep;
            text += item;
        }
        return text;
    }
    void Replace(std::string& line, const std::string& key, const std::string& value)
    {
        if (auto at = line.find(key); at != line.npos)
            line.replace(at, key.size(), value);
    }
    std::string Rename(std::string line, const Aliases& aliases)
    {
        constexpr auto space = " \t";
        const auto start = line.find_first_not_of(space);
        const auto first = line.find(',');
        if (first == line.npos || start >= first || !Digits(line.substr(start, first - start)))
            return line;
        const auto at = line.find_first_not_of(space, first + 1);
        const auto end = line.find(',', at);
        if (end != line.npos)
            if (auto it = aliases.find(line.substr(at, end - at)); it != aliases.end())
                line.replace(at, end - at, it->second);
        return line;
    }
} // namespace stories::install::package

namespace stories::install
{
    using namespace package;
    namespace
    {
        struct tResource
        {
            const char* role;
            const char* path;
        };
        constexpr tResource Common[] = {
            {"HANDLING", "data/handling.cfg"},
            {"DEFAULT", "data/default.dat"},
            {"WATER", "data/water.dat"},
            {"MAIN_SCM", "data/main.scm"},
            {"MISSION_INDEX", "data/script/missions.sha256"},
            {"HOST_GTA3_INDEX", ".install/host/gta3.dir"},
            {"HOST_INTERIOR_INDEX", ".install/host/gta_int.dir"},
            {"MODEL_BINDINGS", "data/maps/models.tsv"},
            {"SPLASHES", "txd"},
            {"TIMECYCLE", "data/timecyc.dat"},
            {"INFO_ZONE", "data/info.zon"},
            {"MAP_ZONE", "data/map.zon"},
            {"PATHS", "data/paths"},
            {"CARCOLS", "data/carcols.dat"},
            {"AUDIO", "audio"},
            {"SFX", "audio/sfx"},
            {"ANIM", "anim"},
            {"RADAR", "data/radar.tsv"},
        };
        constexpr tResource Vcs[] = {
            {"SPEECH", ".install/speech.txt"},
            {"RESIDENT_SPEECH", ".install/resident-speech.txt"},
            {"MISSION_AUDIO", ".install/mission-audio.dat"},
            {"PED_IFP", "anim/ped.ifp"},
            {"OBJECT", "data/object.dat"},
            {"GAME_TEXT", "text/american.gxt"},
            {"PARTICLES", "models/vcparticle.txd"},
            {"FONTS", "data/fonts.dat"},
            {"FONT_TXD", "models/fonts.txd"},
            {"HUD", "models/hud.txd"},
            {"ICONS", "models/vcsicons.txd"},
            {"EMPIRE_HUD", "models/emphud.txd"},
            {"WEATHER", "data/weather.dat"},
            {"EMPIRE", "data/empire.dat"},
            {"SITES", "data/maps/empire.dat"},
            {"BUILDINGS", "data/maps/buildings.dat"},
            {"ROOMS", "data/maps/rooms.tsv"},
            {"SHELLS", "data/maps/shells.tsv"},
            {"ENEX", "data/maps/enex.tsv"},
            {"MODEL_TABLE", "data/models.tsv"},
            {"MODEL_KEYS", "data/modelkeys.tsv"},
            {"SCRIPT_COL", "data/scriptcol.dat"},
            {"OBJECTS", "data/objects.tsv"},
            {"WEAPONS", "data/weapon.dat"},
            {"VEHICLES", "data/vehicles.tsv"},
            {"POSES", "data/vcposes.tsv"},
            {"CUTSCENES", "data/cutscenes.tsv"},
            {"RETARGET", ".install/retarget"},
            {"LINES", "text/lines.tsv"},
            {"SOLDIER", "text/soldier.tsv"},
            {"RADIO_NAMES", "text/radio-names.txt"},
            {"EFFECTS", "audio/sfx/VCS"},
            {"VEHICLE_AUDIO", "data/vehaudio.dat"},
            {"DEBUG_DATA", "data"},
        };
        constexpr tResource Lcs[] = {
            {"OBJECT", "data/object.dat"},           {"WEAPONS", "data/weapon.dat"},
            {"FERRY", "data/maps/ferry.dat"},        {"ICONS", "models/lcsicons.txd"},
            {"RADAR_ICONS", "data/lcsicons.tsv"},    {"BOOT_SCM", ".install/host/scr.scm"},
            {"BOOT_TEXT", ".install/host/text.gxt"}, {"GAME_TEXT", "text/english.gxt"},
            {"PARTICLES", "models/lcparticle.txd"},  {"NAV_ZONE", "data/navig.zon"},
            {"OUTFITS", "data/outfits.tsv"},         {"ENTITIES", "data/maps/entities.tsv"},
            {"PED_MODELS", "data/pedmodels.tsv"},    {"BUILDINGS", "data/maps/bindings.tsv"},
            {"VEHICLES", "data/vehicles.tsv"},       {"ROSTER", ".install/roster.tsv"},
        };

        struct tBinding
        {
            std::string slot, old, kind, name;
            int source;
            u32 key;
            bool suffix;
        };

        Aliases Bind(const fs::path& root, const fs::path& work, View game, const Rows& ide, const Rows& defaults,
                     const Rows& world, const fs::path& archive)
        {
            std::set<std::string> reserved, available;
            for (std::string_view group : {"models", ".install/host"})
                for (auto& file : fs::directory_iterator(root / group))
                {
                    auto ext = Lower(file.path().extension().string());
                    if (ext != (group == "models" ? ".img" : ".dir") || Lower(file.path().filename().string()) == "world.img")
                        continue;
                    auto names = ext == ".dir" ? CStoryArchive::Names(SmallFile(file.path()))
                                               : CStoryArchive::Names(CImgArchive(file.path()).Directory());
                    for (auto& entry : names)
                    {
                        auto name = Lower(entry);
                        if (!name.ends_with(".dff"))
                            continue;
                        name.resize(name.size() - 4);
                        reserved.insert(name);
                        if (file.path() == archive)
                            available.insert(name);
                    }
                }
            for (auto list : {&defaults, &world})
                for (auto& line : *list)
                    if (line.starts_with("IDE "))
                        for (auto& row : Read(Resource(root, work, line.substr(4))))
                        {
                            auto a = Fields(row);
                            if (a.size() >= 3 && Digits(a[0]))
                                reserved.insert(Lower(a[1]));
                        }
            std::vector<tBinding> rows;
            std::map<int, int> counts;
            std::map<std::string, int> candidates;
            for (auto& line : ide)
            {
                auto a = Fields(line);
                if (a.size() < 3 || !Digits(a[0]))
                    continue;
                auto old = a[1], kind = old.substr(0, 3);
                if (kind != "vcw" && kind != "vca" && kind != "lcp" && kind != "lcm" && kind != "lcb")
                    continue;
                auto end = old.find_first_not_of("0123456789", 3);
                if (end == 3 || old.size() == 3 || (end != old.npos && old[end] != '_'))
                    continue;
                int source = kind == "lcb" ? -1 : std::stoi(old.substr(3));
                u32 ptr = u32(source) < Word(game, 56) ? Word(game, Word(game, 60) + 4 * source) : 0;
                u32 key = ptr ? Word(game, ptr + 8) : 0;
                auto name = CStoryNames::Lookup(key);
                rows.push_back({a[0], old, kind, name, source, key, end != old.npos});
                if (kind != "lcm")
                {
                    ++counts[source];
                    ++candidates[name];
                }
            }
            Aliases aliases;
            Rows bindings;
            for (auto& [slot, old, kind, name, source, key, suffix] : rows)
            {
                if (available.contains(old) && !suffix && counts[source] == 1 && candidates[name] == 1 &&
                    !reserved.contains(name) && !name.empty() && name.size() <= 19 &&
                    name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == name.npos &&
                    !name.ends_with("_nt") && !name.ends_with("_dy") && !name.ends_with("_vlo") &&
                    !name.ends_with("_dam") &&
                    !(name.size() >= 3 && name.substr(name.size() - 3, 2) == "_l" && isdigit(name.back())))
                {
                    aliases[old] = name;
                    reserved.insert(name);
                }
                std::ostringstream row;
                row << (kind == "vcw" && !suffix ? "canonical"
                        : kind == "lcm"          ? "object"
                                                 : "map")
                    << '\t' << source << '\t' << slot << '\t' << old << '\t'
                    << (aliases.contains(old) ? name : old) << '\t' << std::hex << std::setfill('0')
                    << std::setw(8) << key << '\t' << (name.empty() ? "-" : name);
                bindings.push_back(row.str());
            }
            Require(!bindings.empty(), "No model bindings");
            Write(work / "data/maps/models.tsv", bindings);
            return aliases;
        }
    } // namespace
    void CStoryPackage::Convert(const fs::path& root, const fs::path& work, View game, bool liberty,
                                const std::function<void()>& poll)
    {
        const std::string base = liberty ? "lcworld" : "city";
        auto archive = root / "models" / (base + ".img");
        auto defaults = Read(root / "data/default.dat");
        auto world = Read(root / (liberty                               ? "data/gta_lcs.dat"
                                  : fs::exists(root / "data/story.dat") ? "data/story.dat"
                                                                        : "data/gta_vcs.dat"));
        auto ide = Read(root / "data/maps" / (base + ".ide"));
        const std::string original = liberty ? "UPDATE\\GTALCS\\" : "UPDATE\\GTAVCS\\";
        auto prefix = "UPDATE\\" + Upper(root.filename().string()) + "\\";
        for (auto list : {&defaults, &world})
            for (auto& line : *list)
                Replace(line, original, prefix);
        Directories(work, "data/maps");
        Directories(work, "models");
        auto aliases = Bind(root, work, game, ide, defaults, world, archive);
        CStoryLights lights;
        if (liberty)
            lights.Collect(root, game);
        CWorldArchive::Prepare(archive, work, aliases, lights, poll);
        for (auto& line : ide)
            line = Rename(line, aliases);
        Write(work / "data/maps/world.ide", ide);
        Rows lines{liberty ? "#STORIES GAME LCS" : "#STORIES GAME VCS"};
        auto add = [&](std::string role, std::string path)
        {
            if (role == "DEFAULT" && original != prefix)
            {
                path = "data/stock.dat";
                Write(work / path, defaults);
            }
            Require(fs::exists(work / path) || fs::exists(root / path), "Missing resource " + path);
            lines.push_back("#STORIES " + role + " " + prefix + Upper(fs::path(path).make_preferred().string()));
        };
        for (auto r : Common)
            add(r.role, r.path);
        if (liberty)
        {
            for (auto r : Lcs)
                add(r.role, r.path);
            add("TRANSIT", "data/paths/transit.dat");
            if (fs::exists(root / "data/maps/samplers.tsv"))
                add("LCS_SAMPLERS", "data/maps/samplers.tsv");
            if (fs::exists(root / "data/maps/sectors.tsv"))
                add("LCS_SECTORS", "data/maps/sectors.tsv");
        }
        else
            for (auto r : Vcs)
                add(r.role, r.path);
        add("RADIO", "audio/config/radio.dat");
        int index = 0;
        bool bind = false;
        for (auto line : world)
        {
            if (line == "IMG " + prefix + "MODELS\\GTA3.IMG")
            {
                lines.emplace_back("#STORIES BIND MODELS");
                bind = true;
            }
            else if (line == "IMG " + prefix + "MODELS\\" + Upper(base) + ".IMG")
                line = "IMG " + prefix + "MODELS\\WORLD.IMG";
            else if (line == "IDE " + prefix + "DATA\\MAPS\\" + Upper(base) + ".IDE")
                line = "IDE " + prefix + "DATA\\MAPS\\WORLD.IDE";
            else if (line.starts_with("IPL " + prefix) && line.ends_with(".IPL"))
            {
                auto data = Read(Resource(root, work, line.substr(4)));
                auto path = "data\\maps\\w" + std::to_string(index++) + ".ipl";
                for (auto& row : data)
                    row = Rename(row, aliases);
                Write(work / path, data);
                line = "IPL " + prefix + Upper(path);
            }
            Require(!line.starts_with("IMG ") || line.size() <= 42, "IMG path exceeds SA limit");
            lines.push_back(line);
        }
        Require(bind && index, "Incomplete map resource list");
        CStorySlots slots(root, work, lines, prefix);
        slots.Maps(liberty);
        if (liberty)
        {
            CLibertyVehicles::Convert(root, work, game, lights, poll);
            lights.Verify();
            slots.Liberty(defaults);
        }
        else
            slots.Vice(poll);
        slots.Stock(liberty);
        if (liberty)
            slots.Doors(game);
        Directories(work, ".install");
        Write(work / ".install/stock.dat", lines);
        fs::rename(work / "data/handling.cfg", work / ".install/handling.cfg");
    }
} // namespace stories::install
