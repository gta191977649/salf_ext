#include "Installer/ViceScript.h"
#include "Installer/VehicleColours.h"
#include "Scripts/ScriptImage.h"
#include <charconv>
#include <numbers>
#include <format>

namespace stories::install::vice
{
    namespace
    {
        constexpr double Radians = std::numbers::pi / 180;
        using Fields = std::vector<std::string_view>;
        int Integer(std::string_view s, int base = 10)
        {
            int value;
            Require(std::from_chars(s.data(), s.data() + s.size(), value, base).ec == std::errc{},
                    "Invalid SCM integer");
            return value;
        }
        bool Numeric(std::string_view s)
        {
            return !s.empty() && s.find_first_not_of("0123456789") == std::string_view::npos;
        }
        double Real(std::string_view s)
        {
            return std::stod(std::string(s));
        }
        Marker ReadDoor(const Fields& f, size_t first)
        {
            return {Real(f.at(first)), Real(f.at(first + 1)), Real(f.at(first + 2)), Real(f.at(first + 3))};
        }
        double Degrees(double angle)
        {
            const auto d = std::fmod(angle, 360.);
            if (d == 0)
                return 0; // Normalize negative zero before converting the heading to an IPL quaternion.
            return d < 0 ? d + 360 : d;
        }

        struct tEntry
        {
            Marker door;
            int kind, building;
        };
        struct tTables
        {
            std::vector<tEntry> entries;
            std::map<int, int> states;
            std::vector<u32> hashes;
            std::map<int, char> types;
            char fallback = 0;
            std::map<int, std::array<int, 3>> props;

            void Read(const std::vector<Fields>& cmds, View script)
            {
                for (size_t i = 0; i < cmds.size(); ++i)
                {
                    const auto& f = cmds[i];
                    if (i >= 6 && f[3] == "op=0006" && f.size() == 6 && f[5].starts_with("\"SH_"))
                    {
                        tEntry entry{};
                        bool valid = true;
                        for (int j = 0; j < 6; ++j)
                        {
                            const auto& r = cmds[i - 6 + j];
                            if (r.size() != 6 || r[3] != (j < 4 ? "op=0005" : "op=0004") || !r[4].starts_with("$"))
                            {
                                valid = false;
                                break;
                            }
                            if (j < 4)
                            {
                                const u32 ip = Integer(r[2].substr(5), 16) + 8;
                                Require(Size(ip) + 5 <= script.size(), "Invalid VCS store literal");
                                entry.door[j] = script[ip + 4] == 9 ? Float(script, ip + 5) : Real(r[5]);
                            }
                            else
                                (j == 4 ? entry.kind : entry.building) = Integer(r[5]);
                        }
                        if (valid)
                            entries.push_back(entry);
                    }
                    if (f[3] == "op=001b" && f.size() == 6 && f[4] == "@0=0" && f[5] == "0" &&
                        i + 61 <= cmds.size())
                    {
                        std::map<int, int> block;
                        for (int j = 0; j < 10; ++j)
                        {
                            const auto& test = cmds[i + 4 * j];
                            const auto& set = cmds[i + 4 * j + 2];
                            if (test.size() != 6 || test[3] != "op=001b" || test[4] != "@0=0" ||
                                test[5] != std::to_string(j) || cmds[i + 4 * j + 1][3] != "op=0022" ||
                                set.size() != 6 || set[3] != "op=0004" || set[4] != "@0=0")
                                break;
                            block[j] = Integer(set[5]);
                        }
                        if (block.size() == 10)
                        {
                            states = block;
                            for (int j = 39; j < 61; ++j)
                            {
                                auto& r = cmds[i + j];
                                if (r.size() == 6 && r[3] == "op=0004" && r[4] == "@4=0")
                                    hashes.push_back(Integer(r[5]));
                            }
                        }
                    }
                    if (i < 2 || f[3] != "op=037b")
                        continue;
                    if (f.size() == 8 && f[5] == "-1" && f[6] == "@3=0" && f[7].size() == 3 && f[7][0] == '"' &&
                        std::isupper((unsigned char)f[7][1]))
                    {
                        auto& test = cmds[i - 2];
                        if (test.size() == 6 && test[3] == "op=001b" && test[4] == "@1=0")
                            types[Integer(test[5])] = f[7][1];
                        else
                            fallback = f[7][1];
                    }
                    auto& prev = cmds[i - 1];
                    if (f.size() == 10 && f[6] == "@0=0" && prev.size() == 6 && prev[3] == "op=02e2" &&
                        prev[4] == "@0=0")
                        props[Integer(f[7])] = {Integer(prev[5]), Integer(f[8]), Integer(f[9])};
                }
                Require(entries.size() == 30 && states.size() == 10 && hashes.size() == 6 && types.size() == 8 &&
                            fallback && props.size() == 26,
                        "Incomplete VCS shop registrations");
            }
        };
    } // namespace

    CViceScript::CViceScript(CISOReader& disc, const CViceData& game, const fs::path& inventory)
    {
        const auto script = disc.Read(disc.Find("MAIN.SCM"));
        m_Names = scm::ReadLayout(script, GetStoryProfile(eStory::VCS)).modelNames;
        const auto length = fs::file_size(inventory);
        Require(length && length < 64 * 1024 * 1024, "Invalid VCS script inventory");
        std::string text(length, 0);
        Require(bool(std::ifstream(inventory, std::ios::binary).read(text.data(), length)),
                "Missing VCS script inventory");
        std::string_view scan(text);
        std::vector<Fields> resident;
        std::map<int, double> mall;
        using tVariable = std::tuple<int, int, int>;
        std::map<tVariable, std::set<int>> values;
        std::set<tVariable> bases;
        int scope = 0, players = 0;
        Fields f;
        while (!scan.empty())
        {
            const auto eol = scan.find('\n');
            auto line = scan.substr(0, eol);
            scan.remove_prefix(eol == scan.npos ? scan.size() : eol + 1);
            f.clear();
            while (!line.empty())
            {
                const auto n = line.find_first_of(" \t\r");
                if (n)
                    f.push_back(line.substr(0, n));
                line.remove_prefix(n == line.npos ? line.size() : n + 1);
            }
            Require(f.size() >= 4 && f[1].starts_with("m=") && f[3].starts_with("op="), "Malformed SCM inventory");
            const int segment = Integer(f[1].substr(2)), op = Integer(f[3].substr(3), 16);
            if (op == 0x28)
            {
                const u32 ip = Integer(f[2].substr(5), 16) + 8;
                Require(ip + 18 <= script.size() && script[ip + 3] == 9 && script[ip + 8] == 9 &&
                            script[ip + 13] == 9,
                        "Invalid CREATE_PLAYER coordinates");
                spawn = {Float(script, ip + 4), Float(script, ip + 9), Float(script, ip + 14)};
                ++players;
            }
            if (op == 0x145 && f[0] == "MAIN")
            {
                Require(f.size() == 14, "Invalid SET_GARAGE");
                auto& g = garages.emplace_back();
                for (unsigned i = 0; i < 8; ++i)
                    g[i] = Real(f[4 + i]);
            }
            if (segment == -1)
            {
                resident.push_back(f);
                if (op == 5 && f.size() >= 6 && f[4].starts_with("$"))
                {
                    const int slot = Integer(f[4].substr(1));
                    if (slot >= 1954 && slot < 2010 && !mall.contains(slot))
                        mall[slot] = Real(f[5]);
                }
                if (op == 0x37b && f.size() >= 16 && f[6].starts_with("\"SH_SH"))
                {
                    auto name = std::string(f[5].substr(1, f[5].size() - 2));
                    auto hash = u32(Integer(f[7]));
                    const auto match = std::find_if(game.rooms.begin(), game.rooms.end(),
                                                    [&](auto& r) { return r.hash == hash && r.state == 1; });
                    Require(match != game.rooms.end(), "Missing VCS safehouse swap");
                    doors.push_back({name == "ARMYB" ? "ARMYH" : name, match->dimension, ReadDoor(f, 8),
                                     ReadDoor(f, 12), 1.5});
                }
            }

            // Local indices repeat between SCM functions. Keep assignments and forwarded
            // model literals within the caller's segment and frame.
            if (op == 0x26 || op == 0x238)
                ++scope;
            auto variable = [&](std::string_view key)
            { return tVariable{segment, key[0] == '@' ? scope : -1, Integer(key.substr(1))}; };
            if (op == 0x37a || op == 0x37b)
                for (size_t j = 5; j < f.size(); ++j)
                    if (f[j][0] == '$' || f[j][0] == '@')
                        if (auto it = values.find(variable(f[j])); it != values.end())
                            m_Forwarded.insert(it->second.begin(), it->second.end());
            if (op != 0x92 && op != 0x1aa && op != 0x13f && op != 0x1f9 && op != 0x2e2)
                continue;
            auto dst = f.at(4);
            if (op != 0x2e2 && Numeric(dst))
                m_Numeric.insert(Integer(dst));
            if (dst[0] != '$' && dst[0] != '@')
                continue;
            if (op != 0x2e2)
                bases.insert(variable(dst));
            else if (Numeric(f.at(5)))
                values[variable(dst)].insert(Integer(f[5]));
        }
        for (auto [segment, frame, slot] : bases)
            for (;; ++slot)
            {
                const auto it = values.find({segment, frame, slot});
                if (it == values.end())
                    break;
                m_Numeric.insert(it->second.begin(), it->second.end());
                if (frame != -1)
                    break;
            }
        Require(players == 1 && !garages.empty() && mall.size() == 56, "Incomplete VCS world inventory");
        for (int i = 0; i < 7; ++i)
        {
            tDoor door{"MALL" + std::to_string(i + 1), Mall, {}, {}, 4};
            for (int j = 0; j < 8; ++j)
                (j < 4 ? door.entry : door.exit)[j % 4] = mall.at(1954 + i + j * 7);
            doors.push_back(door);
        }

        tTables tables;
        tables.Read(resident, script);
        std::set<int> furnished;
        const auto data = game.data;
        const auto table = Word(data, 0x94);
        int number = 0;
        for (const auto& [entry, kind, building] : tables.entries)
        {
            const auto hash = tables.hashes.at(building - 1 + (entry[0] < 0 ? 0 : 3));
            const auto state = tables.states.at(kind);
            const auto match = std::find_if(game.rooms.begin(), game.rooms.end(),
                                            [&](auto& r) { return r.hash == hash && r.state == u32(state); });
            Require(match != game.rooms.end(), "Missing VCS store swap");
            const int dim = match->dimension;
            // The room record can point to a furnishing overlay. The door and
            // prop markers are attached to the swapped shell in the same sector.
            const auto shell = std::find_if(game.groups.begin(), game.groups.end(),
                                            [&](auto& pair)
                                            {
                                                auto& key = pair.first;
                                                return key.dimension == dim && pair.second.swapped &&
                                                       int16_t(HalfWord(data, game.Model(key.model) + 32)) >= 0;
                                            });
            Require(shell != game.groups.end(), "Missing VCS store shell");
            const auto& matrix = game.entities.at(shell->first.entity).matrix;
            const int group = int16_t(HalfWord(data, game.Model(shell->first.model) + 32));
            Require(u32(group) < Word(data, table), "Invalid VCS store marker group");
            const auto count = Word(data, table + 4 + group * 8), base = Word(data, table + 8 + group * 8);
            Require(base + 48ull * count <= data.size(), "Invalid VCS store markers");
            const auto tag = tables.types.contains(state) ? tables.types.at(state) : tables.fallback;
            const bool add = furnished.insert(dim).second;
            int exits = 0, item = 0;
            for (u32 i = 0; i < count; ++i)
            {
                const auto at = base + i * 48;
                const auto category = data[at], subtype = data[at + 1];
                const auto p = Apply(matrix, Vector(data, at + 16));
                const auto angle = Degrees((std::atan2(-matrix[4], matrix[5]) - Float(data, at + 32)) / Radians);
                if (category == 2 && !subtype)
                {
                    doors.push_back(
                        {std::format("SHOPMON_{:02}", number++), dim, entry, {p[0], p[1], p[2], angle}, 2});
                    ++exits;
                }
                if (add && subtype && tables.props.contains(category) && std::toupper(data[at + 2]) == tag)
                {
                    const auto [id, hp, mode] = tables.props.at(category);
                    const auto c = std::cos(angle * Radians), s = std::sin(angle * Radians);
                    Require(mode == 2 || mode == 3, "Unknown shop prop damage mode");
                    furniture.push_back({id,
                                         hp,
                                         dim,
                                         -100 * dim - ++item,
                                         {c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, p[0], p[1], p[2], 1}});
                }
            }
            Require(exits == 1, "Missing VCS store exit");
        }
    }

    std::vector<std::pair<std::string, int>> CViceScript::Objects(CISOReader& disc, const CViceData& game,
                                                                  const std::set<int>& mapped) const
    {
        const std::set<std::string> special{"HEALTH", "BODYARMOUR", "INFO", "BRIBE", "KILLFRENZY", "PICKUPSAVE"};
        std::set<std::string> names(m_Names.begin(), m_Names.end());
        names.erase("");
        Require(names.size() == 104, "Incomplete VCS script model table");
        std::map<u32, int> source;
        for (auto [addr, id] : game.models)
            source[Word(game.data, addr + 8)] = id;
        for (auto name : m_Names)
            if (!name.empty() && std::isalpha((unsigned char)name.back()))
                for (char c : std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"))
                {
                    name.back() = c;
                    if (source.contains(ModelKey(name)))
                        names.insert(name);
                }
        std::map<int, std::string> pickups;
        for (auto& name : special)
            pickups[source.at(ModelKey(name))] = name;
        std::vector<std::pair<std::string, int>> result;
        std::set<int> emitted;
        auto request = [&](const std::string& name, int id)
        {
            if (emitted.insert(id).second)
                result.emplace_back(pickups.contains(id) ? pickups.at(id) : name, id);
        };
        for (auto& name : names)
            if (!special.contains(name))
                request(name, source.at(ModelKey(name)));

        // SLUS-21590 keeps three normal and three damaged scales per business.
        const auto elf = disc.Read(disc.Find("SLUS_215.90"));
        for (int i = 6; i < 42; ++i)
        {
            auto name = NameAt(elf, Word(elf, 0x488068 - 0xff000 + i * 4) - 0xff000, 24);
            Require(name.starts_with("eb_"), "Invalid empire building");
            for (auto& ch : name)
                ch = char(std::toupper(ch));
            request(name, source.at(ModelKey(name)));
        }
        auto ids = m_Numeric;
        for (int id : m_Forwarded)
            if (!mapped.contains(id))
                ids.insert(id);
        for (int id : ids)
            if (id >= 370 && id < 7941 && !emitted.contains(id))
                if (auto model = game.Model(id); model && game.data[model + 16] == 1 && !game.Stream(id).empty())
                    request("MODEL_" + std::to_string(id), id);

        // The wheel and winch constructors read these from the resident model index table.
        auto table = Word(game.data, 0x5c);
        request("FERRIS_CABIN", HalfWord(game.data, table + 0x134));
        request("HELI_MAGNET", HalfWord(game.data, table + 0x90));
        for (auto& [id, name] : pickups)
            request(name, id);
        return result;
    }

    void CViceScript::WriteDoors(const fs::path& path, const std::map<int, int>& areas) const
    {
        std::ofstream out(path);
        for (const auto& door : doors)
        {
            const int area = areas.at(door.dimension);
            for (bool inside : {false, true})
            {
                const auto& a = inside ? door.exit : door.entry;
                const auto& b = inside ? door.entry : door.exit;
                const double heading = Degrees(b[3] + (!inside && door.name.starts_with("SHOPMON_") ? 180 : 0));
                out << door.name << ' ' << (inside ? area : 0) << ' ' << Decimal(a[0]) << ' ' << Decimal(a[1])
                    << ' ' << Decimal(a[2]) << ' ' << door.width << " 1.2 " << Decimal(a[3]) << ' '
                    << (inside ? 0 : area) << ' ' << Decimal(b[0] - 2 * std::sin(heading * Radians)) << ' '
                    << Decimal(b[1] + 2 * std::cos(heading * Radians)) << ' ' << Decimal(b[2]) << ' '
                    << Decimal(heading) << '\n';
            }
        }
        out.close();
        Require(bool(out), "Cannot write VCS entrances");
    }
} // namespace stories::install::vice
