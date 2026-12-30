#include "Installer/VehicleColours.h"

namespace stories::install
{
    u32 ModelKey(std::string_view name)
    {
        u32 key = ~0u;
        for (unsigned char c : name)
        {
            key ^= c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
            for (int bit = 0; bit < 8; ++bit)
                key = (key >> 1) ^ ((key & 1) ? 0xedb88320u : 0u);
        }
        return key;
    }

    std::string_view VehicleName(u32 hash)
    {
        // Verified against the US model keys. Names from g3DTZ (see vendor/g3DTZ/LICENSE.md).
        static constexpr std::string_view names[] = {
            "6atv",     "admiral",  "cheetah",  "autogyro", "baggage",  "banshee",  "peren",    "blistac",
            "bmxboy",   "bmxgirl",  "bobcat",   "bulldoze", "burrito",  "cabbie",   "caddy",    "speeder2",
            "pimp",     "deluxo",   "huey",     "hueyhosp", "electrag", "electrap", "esperant", "fbicar",
            "firetruk", "glendale", "greenwoo", "hermes",   "hovercr",  "idaho",    "landstal", "manana",
            "mop50",    "oceanic",  "vicechee", "sanchez",  "stallion", "policem",  "bobo",     "patriot",
            "pony",     "sentinel", "pcj600",   "maverick", "reefer",   "speeder",  "linerun",  "walton",
            "barracks", "predator", "flatbed",  "ammotruk", "biplane",  "moonbeam", "rumpo",    "yola",
            "taxi",     "ambulan",  "stretch",  "faggio",   "quad",     "angel",    "freeway",  "jetski",
            "enforce",  "boxvil",   "benson",   "coach",    "mule",     "voodoo",   "securica", "trash",
            "topfun",   "yankee",   "mrwhoo",   "sandking", "rhino",    "dinghy",   "marquis",  "rio",
            "tropic",   "forklift", "streetfi", "virgo",    "stinger",  "bfinject", "pheonix",  "squalo",
            "jetmax",   "mesa",     "vcnmav",   "polmav",   "sparrow",  "sesparow", "scarab",   "chollo",
            "comet",    "cuban",    "fbiran",   "gangbur",  "infernus", "regina",   "sabre",    "sabretb",
            "sentxs",   "hunter",   "washin",   "coastg",   "skimmer",  "chopper",  "airtrain"};
        static const auto table = []
        {
            std::map<u32, std::string_view> result;
            for (const auto name : names)
                Require(result.emplace(ModelKey(name), name).second, "duplicate vehicle key");
            return result;
        }();
        auto it = table.find(hash);
        Require(it != table.end(), "unknown vehicle model key " + std::to_string(hash));
        return it->second;
    }

    Bytes ConvertCarColours(View game)
    {
        const auto palette = Word(game, 0x90), table = Word(game, 60);
        Require(palette <= game.size() && game.size() - palette >= 768 && Word(game, 56) == 7941 &&
                    table <= game.size() && (game.size() - table) / 4 >= 7941,
                "invalid vehicle palette tables");
        std::array<u32, 128> colours{};
        std::set<unsigned> used;
        std::vector<u32> models;
        for (unsigned i = 0; i < 128; ++i)
        {
            const auto p = palette + 3 * (128 + i);
            colours[i] = game[p] | (game[p + 1] << 8) | (game[p + 2] << 16);
        }
        for (u32 id = 0; id < 7941; ++id)
        {
            const auto p = Word(game, table + 4 * id);
            Require(p <= game.size() - 17, "invalid vehicle pointer");
            if (!p || game[p + 16] != 6)
                continue;
            Require(p <= game.size() - 0x1a8 && game[p + 0x161] <= 10, "invalid car colour sets");
            if (!game[p + 0x161])
                continue;
            models.push_back(p);
            for (unsigned k = 0; k < 2u * game[p + 0x161]; ++k)
            {
                const auto index = game[p + 0x163 + k];
                Require(index < 128 || index >= 240, "bad car colour index");
                if (index < 128)
                    used.insert(index);
            }
        }
        std::ostringstream rows;
        for (auto p : models)
        {
            rows << VehicleName(Word(game, p + 8));
            for (unsigned k = 0; k < 2u * game[p + 0x161]; ++k)
            {
                unsigned index = game[p + 0x163 + k];
                if (index >= 240)
                {
                    // VCS local colours are per model. Allocate unused PC palette slots for their actual RGB.
                    const auto rgb = Word(game, p + 0x177 + 3 * (index - 240)) & 0xffffff;
                    index = std::find(colours.begin(), colours.end(), rgb) - colours.begin();
                    if (index == colours.size())
                    {
                        while (index && (used.contains(index - 1) || colours[index - 1]))
                            --index;
                        Require(index > 0, "no free PC palette slot");
                        colours[--index] = rgb;
                    }
                    used.insert(index);
                }
                rows << (k % 2 ? "," : ", ") << index;
            }
            rows << "\r\n";
        }
        std::ostringstream out;
        out << "col\r\n";
        for (unsigned i = 0; i < colours.size(); ++i)
        {
            const auto c = colours[i];
            out << (c & 255) << ',' << ((c >> 8) & 255) << ',' << (c >> 16) << " # " << i << "\r\n";
        }
        out << "end\r\ncar\r\n" << rows.str() << "end\r\n";
        return AsBytes(out.str());
    }

    tCarPalette ReadCarColours(std::istream& input, const std::map<u32, int>& keys, unsigned paletteSize)
    {
        enum class eSection
        {
            Start,
            Colours,
            Divider,
            Cars,
            End
        };
        auto section = eSection::Start;
        tCarPalette result;
        std::vector<u32> colours;
        for (std::string line; std::getline(input, line);)
        {
            line.resize(std::min(line.size(), line.find('#')));
            std::replace(line.begin(), line.end(), ',', ' ');
            const auto begin = line.find_first_not_of(" \r\t");
            if (begin == std::string::npos)
                continue;
            line = line.substr(begin, line.find_last_not_of(" \r\t") - begin + 1);
            if (section == eSection::Start && line == "col")
                section = eSection::Colours;
            else if (section == eSection::Colours && line == "end" && colours.size() == paletteSize)
                section = eSection::Divider;
            else if (section == eSection::Divider && line == "car")
                section = eSection::Cars;
            else if (section == eSection::Cars && line == "end")
                section = eSection::End;
            else
            {
                std::istringstream row(line);
                if (section == eSection::Colours)
                {
                    unsigned r, g, b;
                    Require((row >> r >> g >> b) && r <= 255 && g <= 255 && b <= 255 && colours.size() < paletteSize &&
                                (row >> std::ws).eof(),
                            "bad carcols.dat RGB");
                    colours.push_back(r | (g << 8) | (b << 16));
                }
                else
                {
                    Require(section == eSection::Cars, "bad carcols.dat section");
                    std::string name;
                    row >> name;
                    auto model = keys.find(ModelKey(name));
                    Require(model != keys.end(), "unknown carcols.dat model " + name);
                    int set = 0;
                    while (!(row >> std::ws).eof())
                    {
                        unsigned a, b;
                        Require((row >> a >> b) && a < colours.size() && b < colours.size() && set < (paletteSize == 256 ? 8 : 10),
                                "bad colour pair for " + name);
                        Require(result
                                    .emplace(std::pair{model->second, set++},
                                             std::array<u32, 4>{colours[a], colours[b]})
                                    .second,
                                "duplicate carcols.dat model " + name);
                    }
                    Require(set > 0, "missing colours for " + name);
                }
            }
        }
        Require(input.eof() && section == eSection::End && !result.empty(), "incomplete carcols.dat");
        return result;
    }
} // namespace stories::install
