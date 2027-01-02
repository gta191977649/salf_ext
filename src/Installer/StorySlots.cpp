#include "Installer/StorySlots.h"
#include "Installer/StoryArchive.h"
#include "Installer/ViceBank.h"
#include "Installer/LibertyWorld.h"
#include <algorithm>

namespace stories::install
{
    using namespace package;
    CStorySlots::CStorySlots(const fs::path& root, const fs::path& work, Rows& lines, std::string prefix)
        : m_Root(root), m_Work(work), m_Host(root.parent_path().parent_path()), m_Lines(lines),
          m_Prefix(std::move(prefix))
    {
        static const std::set<std::string> sections{"objs", "tobj", "weap", "cars",
                                                    "peds", "hier", "anim", "tanims"};
        for (auto list : {"data/default.dat", "data/gta.dat"})
            for (auto& line : Read(m_Host / list))
            {
                auto items = Fields(line);
                if (items.size() != 2 || Upper(items.front()) != "IDE")
                    continue;
                bool active = false;
                for (auto& row : Read(Source(items[1])))
                {
                    auto a = Fields(Lower(row));
                    if (a.empty())
                        continue;
                    if (a[0] == "end" || sections.contains(a[0]))
                        active = a[0] != "end";
                    else if (active && a.size() >= 3 && Digits(a[0]))
                    {
                        m_Stock.insert(std::stoi(a[0]));
                        m_Reserved.insert(a[1]);
                    }
                }
            }
    }
    std::string CStorySlots::Local(std::string path) const
    {
        return m_Prefix + Upper(fs::path(path).make_preferred().string());
    }
    fs::path CStorySlots::Source(const std::string& path) const
    {
        return Resource(m_Root, m_Work, path);
    }
    std::string& CStorySlots::Find(const std::string& start, const std::string& end)
    {
        std::string* result = nullptr;
        for (auto& line : m_Lines)
            if (line.starts_with(start) && line.ends_with(end))
            {
                Require(!result, "Duplicate resource " + start + end);
                result = &line;
            }
        Require(result, "Missing resource " + start + end);
        return *result;
    }
    std::string CStorySlots::Role(const std::string& role)
    {
        auto key = "#STORIES " + role + " ";
        return Find(key).substr(key.size());
    }
    void CStorySlots::Set(const std::string& role, const std::string& path)
    {
        auto key = "#STORIES " + role + " ";
        Find(key) = key + Local(path);
    }
    void CStorySlots::Image(const std::string& stem, const std::string& path)
    {
        Require(Local(path).size() <= 38, "IMG path too long");
        Find("IMG " + m_Prefix, "\\" + Upper(stem) + ".IMG") = "IMG " + Local(path);
    }

    void CStorySlots::Maps(bool liberty)
    {
        const std::string target = liberty ? "world.ide" : "baxter.ide";
        const std::map<std::string, int> columns =
            liberty ? std::map<std::string, int>{{"MODEL_BINDINGS", 2}, {"BUILDINGS", 3}}
                    : std::map<std::string, int>{{"OBJECTS", 1}};
        struct tFile
        {
            std::string* line;
            std::string name;
            Rows rows;
            int column;
        };
        std::vector<tFile> files;
        auto reserved = m_Stock;
        std::set<int> selected;
        for (auto& line : m_Lines)
        {
            auto a = Fields(line.starts_with("#STORIES ") ? line.substr(1) : line);
            if (a.size() < 2)
                continue;
            auto role = a[0] == "STORIES" ? a[1] : "";
            if (a[0] != "IDE" && a[0] != "IPL" && !columns.contains(role))
                continue;
            bool local = a.back().starts_with(m_Prefix);
            auto name = Lower(fs::path(a.back()).filename().string());
            if (a[0] != "IDE" && (!local || (a[0] == "IPL" && !name.ends_with(".ipl"))))
                continue;
            auto rows = Read(Source(a.back()));
            if (a[0] == "IDE")
            {
                for (auto& row : rows)
                {
                    auto b = Fields(row);
                    if (b.empty() || !Digits(b[0]) || row.find(',') == row.npos)
                        continue;
                    int id = std::stoi(b[0]);
                    reserved.insert(id);
                    if (local && name == target && m_Stock.contains(id))
                        selected.insert(id);
                }
                if (!local || name != target)
                    continue;
            }
            files.push_back({&line, name, std::move(rows), columns.contains(role) ? columns.at(role) : 0});
        }
        if (selected.empty())
            return;
        int next = 20000;
        std::map<int, std::string> mapping;
        for (int id : selected)
        {
            while (reserved.contains(next))
                ++next;
            Require(next < 31815, "Insufficient extended model IDs");
            mapping[id] = std::to_string(next++);
        }
        Directories(m_Work, "data/maps/slots");
        for (auto& file : files)
        {
            bool changed = false;
            for (auto& row : file.rows)
            {
                size_t start = row.find_first_not_of(" \t");
                for (int i = 0; i < file.column && start != row.npos; ++i)
                    start = row.find_first_not_of(" \t,", row.find_first_of(" \t,", start));
                if (start == row.npos)
                    continue;
                auto value = row.substr(start, row.find_first_of(" \t,", start) - start);
                if (!Digits(value))
                    continue;
                if (auto it = mapping.find(std::stoi(value)); it != mapping.end())
                {
                    row.replace(start, value.size(), it->second);
                    changed = true;
                }
            }
            if (!changed)
                continue;
            auto path = "data/maps/slots/" + file.name;
            Write(m_Work / path, file.rows);
            file.line->replace(file.line->rfind(' ') + 1, file.line->npos, Local(path));
        }
    }

    void CStorySlots::Liberty(Rows defaults)
    {
        std::map<int, int> slots;
        for (auto name : {"outfits.tsv", "pedmodels.tsv"})
        {
            auto rows = Read(m_Root / "data" / name);
            for (auto& row : rows)
            {
                auto pos = row.find_last_of(" \t");
                int id = std::stoi(row.substr(pos + 1));
                Require(pos != row.npos && id >= 9 && id < 265 && slots.emplace(id, 28000 + id).second,
                        "Invalid LCS ped");
                row = row.substr(0, pos) + " " + std::to_string(slots.at(id));
            }
            Write(m_Work / "data/slots" / name, rows);
        }
        Rows peds{"peds"};
        for (auto& line : Read(m_Root / "data/peds.ide"))
        {
            auto a = Fields(line);
            if (a.size() < 2 || !Digits(a[0]))
                continue;
            int id = std::stoi(a[0]);
            if (!slots.contains(id))
                continue;
            Require(a[1].starts_with("lcp"), "Expected LCS ped");
            peds.push_back(std::to_string(slots.at(id)) + line.substr(line.find(',')));
            slots.erase(id);
        }
        Require(peds.size() == 167 && slots.empty(), "Incomplete LCS roster");
        peds.emplace_back("end");
        Write(m_Work / "data/slots/peds.ide", peds);
        auto entry = "IDE " + Local("data/peds.ide");
        Require(std::count(defaults.begin(), defaults.end(), entry) == 1, "Missing LCS peds");
        *std::find(defaults.begin(), defaults.end(), entry) = "IDE DATA\\PEDS.IDE\nIDE " +
                                                              Local("data/slots/peds.ide") + "\nIDE " +
                                                              Local("data/slots/vehicles.ide");
        Write(m_Work / "data/slots/default.dat", defaults);
        m_Lines.insert(m_Lines.begin() + 1, "#STORIES LCS_VEHICLES " + Local("data/slots/models.tsv"));
        Set("DEFAULT", "data/slots/default.dat");
        Set("OUTFITS", "data/slots/outfits.tsv");
        Set("PED_MODELS", "data/slots/pedmodels.tsv");
        Image("gta3", "models/slots/gta3.img");
    }

    void CStorySlots::Index(const std::string& stem, const std::string& role, const std::string& dest,
                            const Aliases* vehicles)
    {
        auto index = SmallFile(Source(Role(role)));
        CImgArchive original(m_Host / "models" / (stem + ".img"));
        auto& data = original.Directory();
        Require(index.size() == data.size(), "Host directory changed");
        std::set<std::string> restored;
        size_t pos = 8;
        for (auto name : CStoryArchive::Names(data))
        {
            name = Lower(name);
            Require(!memcmp(&index[pos], &data[pos], 8), "Host IMG addresses changed");
            if (!vehicles && name.ends_with(".dff"))
                m_Reserved.insert(name.substr(0, name.size() - 4));
            if (vehicles ? vehicles->contains(name) : (name.ends_with(".dff") || name.ends_with(".col")))
            {
                restored.insert(name);
                memset(index.data() + pos + 8, 0, 24);
                memcpy(index.data() + pos + 8, name.data(), name.size());
            }
            pos += 32;
        }
        Require(!vehicles || vehicles->size() == restored.size(), "Missing vehicle in host IMG");
        WriteBinary(m_Work / dest, index);
        Set(role, dest);
    }

    void CStorySlots::Weapons(Rows& bindings, const std::set<std::string>& occupied)
    {
        std::set<int> weapons;
        for (auto& line : Read(Source(Role("WEAPONS"))))
        {
            auto fields = Fields(line);
            Require(fields.size() >= 8, "Missing LCS weapon model");
            int id = std::stoi(fields[7]);
            if (id >= 0)
                weapons.insert(id);
        }
        auto ide = Find("IDE " + m_Prefix, "\\WORLD.IDE");
        std::map<std::string, std::string> txds;
        for (auto& line : Read(Source(ide.substr(4))))
        {
            auto fields = Fields(line);
            if (fields.size() > 2 && Digits(fields[0]))
                txds[fields[1]] = fields[2];
        }
        std::map<int, Rows> objects;
        for (auto& line : bindings)
        {
            auto fields = Fields(line);
            if (fields[0] == "object")
                objects[std::stoi(fields[1])] = fields;
        }
        Rows records{"weap"};
        for (int id : weapons)
        {
            auto row = objects.at(id);
            auto key = "lw" + std::to_string(id);
            Require(!m_Stock.contains(26000 + id) && !occupied.contains(key), "LCS weapon slot collision");
            auto slot = std::to_string(26000 + id);
            records.push_back(slot + ", " + key + ", " + txds.at(row[4]) + ", null, 1, 50, 0");
            row[0] = "weapon";
            row[2] = slot;
            row[3] = row[4] = key;
            bindings.push_back(Join(row, "\t"));
        }
        records.emplace_back("end");
        Write(m_Work / "data/full/weap.ide", records);
        m_Lines.insert(std::find(m_Lines.begin(), m_Lines.end(), ide), "IDE " + Local("data/full/weap.ide"));
    }
    void CStorySlots::Stock(bool liberty)
    {
        Directories(m_Work, "data/full");
        std::set<std::string> existing;
        for (auto& line : m_Lines)
            existing.insert(Upper(line));
        Rows extra;
        for (auto& line : Read(m_Host / "data/gta.dat"))
        {
            auto a = Fields(line);
            if (a.size() == 2 && Upper(a[0]) == "IDE" && existing.insert("IDE " + Upper(a[1])).second)
                extra.push_back("IDE " + a[1]);
        }
        m_Lines.insert(
            std::find_if(m_Lines.begin(), m_Lines.end(), [](auto& line) { return line.starts_with("IDE "); }),
            extra.begin(), extra.end());
        Index("gta3", "HOST_GTA3_INDEX", "data/full/gta3.dir");
        Index("gta_int", "HOST_INTERIOR_INDEX", "data/full/gta_int.dir");
        auto bindings = Read(Source(Role("MODEL_BINDINGS")));
        auto occupied = m_Reserved;
        Aliases aliases;
        for (auto& line : bindings)
            occupied.insert(Fields(line).at(4));
        for (auto& line : bindings)
        {
            auto a = Fields(line);
            if (!m_Reserved.contains(a[4]))
                continue;
            Require(occupied.insert(a[3]).second && aliases.emplace(a[4], a[3]).second, "Ambiguous model " + a[4]);
            std::swap(a[3], a[4]);
            line = Join(a, "\t");
        }
        if (liberty)
            Weapons(bindings, occupied);
        Write(m_Work / "data/full/bindings.tsv", bindings);
        Set("MODEL_BINDINGS", "data/full/bindings.tsv");
        Image("world", "models/full/world.img");
        for (auto& line : m_Lines)
        {
            if (aliases.empty())
                break;
            if (!(line.starts_with("IDE " + m_Prefix) || line.starts_with("IPL " + m_Prefix)) ||
                !(line.ends_with("\\WORLD.IDE") || line.ends_with(".IPL")))
                continue;
            auto path = line.substr(4);
            auto data = Read(Source(path));
            bool changed = false;
            for (auto& row : data)
            {
                auto updated = Rename(row, aliases);
                changed |= row != updated;
                row = std::move(updated);
            }
            if (!changed)
                continue;
            auto name = "data/full/" + Lower(fs::path(path).filename().string());
            Write(m_Work / name, data);
            line = line.substr(0, 4) + Local(name);
        }
        if (!liberty)
        {
            ViceRoster();
            Image("gta3", "models/full/gta3.img");
            Profiles();
        }
    }

    void CStorySlots::ViceRoster()
    {
        auto defaults = Read(Source(Role("DEFAULT")));
        std::map<int, std::pair<int, std::string>> translated;
        for (bool ped : {true, false})
        {
            std::string path = ped ? "data/peds.ide" : "data/default.ide", section = ped ? "peds" : "weap";
            auto original = "IDE " + Local(path);
            Require(std::count(defaults.begin(), defaults.end(), original) == 1, "Missing " + path);
            Rows rows{section};
            for (auto& line : Read(Source(Local(path))))
            {
                auto a = Fields(line);
                if (a.size() < 3 || !Digits(a[0]))
                    continue;
                auto key = Lower(a[ped ? 1 : 2]);
                if (!(key.starts_with("vcs") && Digits(key.substr(3))) &&
                    !(ped && (key == "office17" || key == "office18" || key == "office19")))
                    continue;
                if (!ped)
                    a[1] = "vw" + a[2].substr(3);
                int old = std::stoi(a[0]), slot = (ped ? 25000 : 26000) + old;
                Require(!m_Stock.contains(slot) &&
                            translated.emplace(old, std::make_pair(slot, ped ? "ped" : "weapon")).second,
                        "Duplicate VCS source slot");
                a[0] = std::to_string(slot);
                rows.push_back(Join(a, ", "));
            }
            Require(rows.size() == (ped ? 165 : 39), "Invalid VCS " + section + " roster");
            rows.push_back("end");
            auto file = "data/full/" + section + ".ide";
            Write(m_Work / file, rows);
            *std::find(defaults.begin(), defaults.end(), original) =
                "IDE " + Upper(fs::path(path).make_preferred().string()) + "\nIDE " + Local(file);
        }
        Write(m_Work / "data/full/default.dat", defaults);
        Set("DEFAULT", "data/full/default.dat");
        auto models = Read(Source(Role("MODEL_TABLE")));
        for (auto& row : models)
        {
            auto a = Fields(row);
            Require(a.size() == 3, "Malformed VCS model table");
            if (a[2] == "vehicle")
                continue;
            auto& [slot, kind] = translated.at(std::stoi(a[1]));
            Require(kind == a[2], "VCS model category mismatch");
            row = a[0] + " " + std::to_string(slot) + " " + kind;
        }
        Write(m_Work / "data/full/models.tsv", models);
        Set("MODEL_TABLE", "data/full/models.tsv");
        Rows legacy;
        for (auto& [old, entry] : translated)
            legacy.push_back(std::to_string(old) + " " + std::to_string(entry.first) + " " + entry.second);
        Write(m_Work / "data/full/legacy.tsv", legacy);
        m_Lines.insert(m_Lines.begin() + 1, "#STORIES LEGACY_SLOTS " + Local("data/full/legacy.tsv"));
    }
    void CStorySlots::Profiles()
    {
        std::map<std::string, int> names;
        for (auto& line : m_Lines)
            if (line.starts_with("IDE " + m_Prefix))
                for (auto& row : Read(Source(line.substr(4))))
                {
                    auto a = Fields(row);
                    if (a.size() > 2 && Digits(a[0]))
                        ++names[Lower(a[1])];
                }
        Aliases active;
        for (auto& row : Read(Source(Role("MODEL_BINDINGS"))))
        {
            auto a = Fields(row);
            Require(active.emplace(a.at(3), a.at(4)).second, "Duplicate VCS map binding");
        }
        auto profiles = Read(Source(Role("OBJECT")));
        Require(!profiles.empty() && profiles.back() == "*", "Invalid object profiles");
        std::set<std::string> used;
        for (auto& row : profiles)
        {
            auto a = Fields(row);
            if (a.empty() || a[0].starts_with(';') || a[0] == "*")
                continue;
            auto name = active.contains(a[0]) ? active.at(a[0]) : a[0];
            Require(a.size() >= 13 && names[Lower(name)] == 1 && used.insert(Lower(name)).second,
                    "Invalid VCS object " + name);
            Replace(row, a[0], name);
        }
        Require(!used.empty(), "Empty VCS object profiles");
        Write(m_Work / "data/full/object.dat", profiles);
        Set("OBJECT", "data/full/object.dat");
    }

    void CStorySlots::Doors(View game)
    {
        static const std::set<std::string> garageModels{
            "oddjgaragdoor",      "bombdoor",           "door_bombshop",      "vheistlocdoor",
            "door2_garage",       "ind_slidedoor",      "bankjobdoor",        "door_jmsgrage",
            "ind_safeh_gdoor",    "door_sfehousegrge",  "shedgaragedoor",     "door4_garage",
            "door_col_compnd_01", "door_col_compnd_02", "door_col_compnd_03", "door_col_compnd_04",
            "door_col_compnd_05", "impex_door",         "salvgarage",         "door3_garage",
            "leveldoor2",         "double_garage_dr",   "amcogaragedoor",     "towergaragedoor1",
            "towergaragedoor2",   "towergaragedoor3",   "plysve_gragedoor",   "impexpsubgrgdoor",
            "sub_sprayshopdoor",  "ind_plyrwoor",       "8ballsuburbandoor",  "door_nthgrage",
            "hangardoor1",        "hangardoor2",        "neds_door",          "fs_wrhsedoor",
            "jm_contragarage",    "jm_imp_salvgarage",  "door2_sjl"};
        auto profiles = Read(Source(Role("OBJECT")));
        Require(!profiles.empty() && profiles.back() == "*", "Missing LCS object terminator");
        profiles.pop_back();
        std::set<std::string> placed;
        for (auto& line : m_Lines)
            if (line.starts_with("IPL " + m_Prefix))
                for (auto& row : Read(Source(line.substr(4))))
                {
                    auto a = Fields(row);
                    if (a.size() >= 11)
                        placed.insert(a[1]);
                }
        std::map<std::string, u32> doors;
        for (auto& row : Read(Source(Role("MODEL_BINDINGS"))))
        {
            auto a = Fields(row);
            if (a.at(0) != "object" || !placed.contains(a.at(4)) || !garageModels.contains(Lower(a.back())))
                continue;
            u32 ptr = Word(game, Word(game, 60) + 4 * std::stoul(a[1]));
            Require(ptr && Word(game, ptr + 8) == std::stoul(a.at(5), nullptr, 16),
                    "Garage model identity mismatch");
            doors[a[4]] = ptr;
        }
        auto& ide = Find("IDE " + m_Prefix, "\\WORLD.IDE");
        auto world = Read(Source(ide.substr(4)));
        Require(doors.size() > 1, "Missing garage doors");
        for (auto& row : world)
        {
            auto a = Fields(row);
            if (a.size() < 5 || !doors.contains(a[1]))
                continue;
            auto flags = std::stoul(a[4]);
            auto profile = LibertyObjectProfile(game, doors.at(a[1]), flags, true);
            Require(!profile.empty(), "Missing garage profile");
            profiles.push_back(a[1] + " " + profile);
            a[4] = std::to_string(flags | 0x800);
            row = Join(a, ", ");
            doors.erase(a[1]);
        }
        Require(doors.empty(), "Unbound LCS garage");
        profiles.emplace_back("*");
        Write(m_Work / "data/slots/object.dat", profiles);
        Write(m_Work / "data/slots/doors.ide", world);
        ide = "IDE " + Local("data/slots/doors.ide");
        Set("OBJECT", "data/slots/object.dat");
    }
} // namespace stories::install

namespace stories::install
{
    void CStorySlots::Vice(const std::function<void()>& poll)
    {
        auto defaults = Read(Source(Role("DEFAULT")));
        auto roster = Read(m_Root / "data/models.tsv");
        std::map<int, int> bindings, slots;
        for (auto& line : roster)
        {
            auto a = Fields(line);
            if (a.at(2) == "vehicle")
                bindings.emplace(std::stoi(a[1]), std::stoi(a[0]));
        }
        Require(bindings.size() == 111, "Incomplete VCS vehicle roster");
        std::map<int, std::string> donors;
        for (auto& line : Read(m_Host / "data/vehicles.ide"))
        {
            auto a = Fields(line);
            if (a.size() >= 2 && Digits(a[0]))
                donors[std::stoi(a[0])] = Lower(a[1]);
        }
        Aliases aliases;
        Rows extra{"cars"};
        for (auto& line : Read(m_Root / "data/vehicles.ide"))
        {
            auto a = Fields(line);
            if (a.size() < 2 || !Digits(a[0]))
                continue;
            int donor = std::stoi(a[0]);
            if (!bindings.contains(donor))
                continue;
            int source = bindings.at(donor), slot = 22000 + source;
            Require(donors.at(donor) == Lower(a[1]) && source >= 170 && source <= 280 &&
                        slots.emplace(donor, slot).second,
                    "Invalid VCS vehicle donor");
            auto key = "vs" + std::to_string(source);
            aliases.emplace(Lower(a[1]) + ".dff", key + ".dff");
            a[0] = std::to_string(slot);
            a[1] = key;
            extra.push_back(Join(a, ",") + (line.ends_with(',') ? "," : ""));
        }
        Require(aliases.size() == 111, "Incomplete VCS vehicle definitions");
        extra.push_back("end");
        for (auto& line : roster)
        {
            auto a = Fields(line);
            if (a[2] == "vehicle")
                line = a[0] + " " + std::to_string(slots.at(std::stoi(a[1]))) + " vehicle";
        }
        auto original = "IDE " + Local("data/vehicles.ide");
        Require(std::count(defaults.begin(), defaults.end(), original) == 1, "Missing VCS vehicles");
        *std::find(defaults.begin(), defaults.end(), original) =
            "IDE DATA\\VEHICLES.IDE\nIDE " + Local("data/slots/vehicles.ide");
        Directories(m_Work, "data/slots");
        Write(m_Work / "data/slots/default.dat", defaults);
        Write(m_Work / "data/slots/vehicles.ide", extra);
        Write(m_Work / "data/slots/models.tsv", roster);
        Index("gta3", "HOST_GTA3_INDEX", "data/slots/host.dir", &aliases);
        CViceBank::Convert(m_Root, m_Work, std::move(aliases), poll);
        m_Lines.insert(m_Lines.begin() + 1, "#STORIES VEHICLE_BASES " + Local("data/models.tsv"));
        Set("DEFAULT", "data/slots/default.dat");
        Set("MODEL_TABLE", "data/slots/models.tsv");
        Image("gta3", "models/slots/gta3.img");
        Image("baxter", "models/slots/baxter.img");
    }
} // namespace stories::install
