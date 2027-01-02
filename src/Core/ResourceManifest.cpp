#include "Core/ResourceManifest.h"
#include "Installer/TextureConverter.h"
#include "Installer/VehicleConverter.h"
#include <windows.h>

namespace stories
{
    static std::string ReadList(const fs::path& file)
    {
        std::ifstream in(file, std::ios::binary);
        Require(in && fs::file_size(file) <= 1024 * 1024, "Missing or oversized list " + file.string());
        std::string data(std::istreambuf_iterator<char>(in), {});
        Require(data.find('\0') == std::string::npos, "Binary load list " + file.string());
        return data;
    }

    tResourcePath CResourceManifest::Resolve(const std::string& path, bool directory) const
    {
        auto relative = fs::path(path);
        Require(!relative.has_root_path() && !path.empty() && path.size() < 240 &&
                    path.find_first_of(":*?\"<>|") == std::string::npos,
                "Invalid resource path " + path);
        auto absolute = m_Root.parent_path().parent_path();
        for (const auto& part : relative)
        {
            const auto name = part.string();
            Require(!name.empty() && name.back() != '.' && name.back() != ' ', "Unsafe path " + path);
            absolute /= part;
            const auto attributes = GetFileAttributesW(absolute.c_str());
            Require(attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT),
                    "Missing or unsafe resource " + path);
        }
        Require(directory ? fs::is_directory(absolute) : fs::is_regular_file(absolute),
                "Wrong resource type " + path);
        return {relative.make_preferred().string(), absolute.string()};
    }

    const tResourcePath* CResourceManifest::Find(const std::string& role) const
    {
        auto it = m_Paths.find(role);
        return it == m_Paths.end() ? nullptr : &it->second;
    }

    const tResourcePath& CResourceManifest::Get(const std::string& role) const
    {
        if (const auto* path = Find(role))
            return *path;
        throw std::runtime_error("Missing Stories role " + role);
    }

    void CResourceManifest::Parse(const std::string& text, bool defaults)
    {
        static const std::set<std::string> directories = {"SPLASHES", "AUDIO",    "SFX",       "ANIM",
                                                          "PATHS",    "RETARGET", "DEBUG_DATA"};
        std::istringstream lines(text);
        bool marker = false, ended = false;
        std::string bind, line;
        size_t start = 0, number = 0;
        while (std::getline(lines, line))
        {
            const auto where = std::string(defaults ? "default list:" : "gta.dat:") + std::to_string(++number);
            const auto offset = start;
            start += line.size() + 1;
            Require(line.size() < 255, where + " line too long");
            std::istringstream row(line);
            std::string kind, name, path, extra;
            if (!(row >> kind))
                continue;
            if (kind == "#STORIES")
            {
                Require(!defaults && !ended && (row >> name >> path) && !(row >> extra),
                        where + " malformed declaration");
                if (name == "GAME")
                {
                    Require(!marker && path == (m_Story == eStory::VCS ? "VCS" : "LCS"),
                            where + " wrong or duplicate game");
                    marker = true;
                }
                else if (name == "BIND")
                {
                    Require(bind.empty() && path == "MODELS", where + " invalid archive binding");
                    bind = path;
                }
                else
                {
                    Require(name != "WORLD" && name != "MODELS" &&
                                m_Paths.emplace(name, Resolve(path, directories.contains(name))).second,
                            where + " invalid or duplicate role " + name);
                }
                continue;
            }
            if (kind.starts_with('#'))
                continue;
            Require(!ended && (bind.empty() || kind == "IMG"), where + " unexpected directive");
            if (kind == "EXIT")
            {
                ended = true;
                continue;
            }
            if (kind == "SPLASH")
                continue;
            if (kind == "COLFILE")
                Require(bool(row >> name) && name.size() == 1 && name[0] >= '0' && name[0] <= '9',
                        where + " invalid COLFILE level");
            Require(kind == "IMG" || kind == "IDE" || kind == "IPL" || kind == "COLFILE" || kind == "TEXDICTION" ||
                        kind == "MODELFILE" || kind == "HIERFILE",
                    where + " unsupported directive " + kind);
            Require((row >> path) && (!(row >> extra) || extra.starts_with('#')), where + " invalid path");
            auto resolved = Resolve(path);
            m_Signature += std::to_string(fs::last_write_time(resolved.absolute).time_since_epoch().count()) + ";";
            if (kind == "IMG")
            {
                Require(!defaults && !m_nPlacements && m_Archives.size() < 6 && path.size() <= 38,
                        where + " invalid IMG order, count or length");
                Require(_stricmp(resolved.engine.c_str(), "MODELS\\GTA3.IMG") &&
                            _stricmp(resolved.engine.c_str(), "MODELS\\GTA_INT.IMG"),
                        where + " duplicate host archive");
                for (const auto& other : m_Archives)
                    Require(_stricmp(other.path.absolute.c_str(), resolved.absolute.c_str()),
                            where + " duplicate IMG");
                const auto prefix = m_Root.string() + "\\";
                const bool owned = !_strnicmp(resolved.absolute.c_str(), prefix.c_str(), prefix.size());
                if (!bind.empty())
                    Require(owned && m_Paths.emplace(bind, resolved).second, where + " invalid bound IMG");
                m_Archives.push_back(
                    {resolved, bind, offset + line.find(path, line.find(kind) + kind.size()), number, owned});
                bind.clear();
            }
            else if (kind == "IDE")
            {
                Require(!m_nPlacements, where + " IDE after IPL");
                m_Definitions.emplace_back(resolved.absolute);
            }
            else if (kind == "IPL")
            {
                Require(!defaults && !m_Archives.empty() && !m_Definitions.empty(), where + " premature IPL");
                if (!_stricmp(fs::path(path).extension().string().c_str(), ".ipl"))
                    m_Placements.emplace(offset + line.find(path, line.find(kind) + kind.size()), resolved);
                ++m_nPlacements;
            }
        }
        Require(defaults || (marker && bind.empty() && m_nPlacements), "Incomplete Stories load list");
    }

    CResourceManifest CResourceManifest::Load(const fs::path& root, eStory game)
    {
        CResourceManifest result;
        result.m_Root = fs::absolute(root).make_preferred();
        result.m_Story = game;
        auto relative = result.m_Root.lexically_relative(result.m_Root.parent_path().parent_path());
        auto world = result.Resolve((relative / "data/gta.dat").string());
        result.m_Paths.emplace("WORLD", world);
        result.m_List = ReadList(world.absolute);
        result.Parse(result.m_List, false);
        const auto defaults = ReadList(result.Get("DEFAULT").absolute);
        const auto placements = std::exchange(result.m_nPlacements, 0u);
        result.Parse(defaults, true);
        result.m_nPlacements = placements;
        for (auto key : {"HANDLING",
                         "MODELS",
                         "MAIN_SCM",
                         "MISSION_INDEX",
                         "HOST_GTA3_INDEX",
                         "HOST_INTERIOR_INDEX",
                         "MODEL_BINDINGS",
                         "WATER",
                         "SPLASHES",
                         "TIMECYCLE",
                         "PATHS",
                         "AUDIO",
                         "SFX",
                         "ANIM",
                         "CARCOLS",
                         "PARTICLES",
                         "GAME_TEXT",
                         "INFO_ZONE",
                         "MAP_ZONE",
                         "RADAR"})
            result.Get(key);
        if (game == eStory::LCS)
        {
            if (!result.Find("HUD") && fs::is_regular_file(root / install::LibertyWeaponHud))
                result.m_Paths.emplace("HUD", result.Resolve((relative / install::LibertyWeaponHud).string()));
            // SLUS-21423 0x104834 installs the pair from GAME.DTZ + 0xBC.
            // 0x34F2F0 reads pair[1]. The legacy decoder labelled it "multi".
            // Redirect only the unchanged decoder output, preserving custom tables.
            const auto* weapons = result.Find("WEAPONS");
            if (fs::is_regular_file(root / "data/weapon_multi.dat") &&
                (!weapons || fs::equivalent(weapons->absolute, root / "data/weapon.dat")))
            {
                const auto original = weapons ? ReadList(weapons->absolute) : std::string{};
                if (!weapons || Hash256(Bytes(original.begin(), original.end())) ==
                        "dc38e4e82efe60f01f62adba0a6c678ce7f8e375dbc71044248c7a712e25d03e")
                    result.m_Paths["WEAPONS"] = result.Resolve((relative / "data/weapon_multi.dat").string());
            }
            for (auto key : {"BOOT_TEXT", "BOOT_SCM", "NAV_ZONE", "OUTFITS", "ENTITIES", "PED_MODELS", "BUILDINGS",
                             "VEHICLES", "ROSTER", "FERRY"})
                result.Get(key);
        }
        else
        {
            if (!result.Find("WEAPON_FIELDS") && fs::is_regular_file(root / install::ViceWeaponFields))
                result.m_Paths.emplace("WEAPON_FIELDS", result.Resolve((relative / install::ViceWeaponFields).string()));
            for (auto key :
                 {"PED_IFP",         "OBJECT",       "FONTS",       "FONT_TXD",      "HUD",        "ICONS",
                  "EMPIRE_HUD",      "WEATHER",      "EMPIRE",      "SITES",         "BUILDINGS",  "ROOMS",
                  "SHELLS",          "ENEX",         "MODEL_TABLE", "MODEL_KEYS",    "SCRIPT_COL", "OBJECTS",
                  "WEAPONS",         "VEHICLES",     "POSES",       "CUTSCENES",     "RETARGET",   "LINES",
                  "SOLDIER",         "RADIO_NAMES",  "EFFECTS",     "VEHICLE_AUDIO", "DEBUG_DATA", "SPEECH",
                  "RESIDENT_SPEECH", "MISSION_AUDIO"})
                result.Get(key);
        }
        result.m_Signature += world.absolute + defaults + result.m_List;
        auto stamp = [&](const fs::path& path)
        { result.m_Signature += std::to_string(fs::last_write_time(path).time_since_epoch().count()) + ";"; };
        for (auto& [_, path] : result.m_Paths)
            stamp(path.absolute);
        return result;
    }

    void CResourceManifest::Overlay(const std::map<size_t, fs::path>& replacements, const fs::path& output,
                                    const std::map<size_t, fs::path>& placements)
    {
        auto host = m_Root.parent_path().parent_path();
        auto text = m_List;
        // Parse rejects IMG entries after the first IPL. Replace operands in
        // descending byte order so a longer path cannot shift an earlier one.
        for (auto it = placements.rbegin(); it != placements.rend(); ++it)
        {
            auto& original = m_Placements.at(it->first);
            auto path = Resolve(it->second.lexically_relative(host).string());
            text.replace(it->first, original.engine.size(), path.engine);
            original = path;
        }
        for (auto it = replacements.rbegin(); it != replacements.rend(); ++it)
        {
            auto& img = m_Archives.at(it->first);
            auto path = Resolve(it->second.lexically_relative(host).string());
            Require(path.engine.size() <= 38, "Mod IMG path too long");
            text.replace(img.operand, img.path.engine.size(), path.engine);
            img.path = path;
            if (!img.role.empty())
                m_Paths.at(img.role) = path;
        }
        std::ofstream stream(output, std::ios::binary);
        stream << text;
        stream.close();
        Require(bool(stream), "Cannot write mod load list");
        m_Paths.at("WORLD") = Resolve(output.lexically_relative(host).string());
        m_Signature += text;
    }
} // namespace stories
