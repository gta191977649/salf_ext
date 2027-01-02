#include "Installer/LcsPlayerArchive.h"
#include "Installer/PedSkin.h"
#include "Installer/ImgArchive.h"
#include "Installer/RwSection.h"
#include <charconv>
#include <sstream>
namespace stories::install
{
    namespace
    {
        int Slot(std::string_view line)
        {
            const auto comma = line.find(',');
            if (comma == std::string_view::npos)
                return -1;
            int value = 0;
            const auto result = std::from_chars(line.data(), line.data() + comma, value);
            return result.ec == std::errc() && result.ptr == line.data() + comma ? value : -1;
        }

        void Write(const fs::path& path, View data)
        {
            Safe(path);
            std::ofstream file(path, std::ios::binary);
            file.write(reinterpret_cast<const char*>(data.data()), data.size());
            file.close();
            Require(bool(file), "Failed to stage LCS pedestrians");
        }
    } // namespace

    void CLcsPlayerArchive::Convert(const fs::path& host, const fs::path& models, const fs::path& output,
                                    const std::function<void()>& poll)
    {
        const auto original = SmallFile(host / "data/peds.ide");
        const std::string text(original.begin(), original.end());
        std::map<int, std::pair<size_t, size_t>> lines;
        std::set<int> available;
        for (size_t at = 0; at < text.size();)
        {
            const auto end = text.find_first_of("\r\n", at);
            const auto slot = Slot(std::string_view(text).substr(at, end - at));
            if (slot >= 0)
            {
                Require(lines.emplace(slot, std::pair{at, std::min(end, text.size()) - at}).second,
                        "Duplicate host pedestrian slot");
                if (slot >= 25 && slot < 265)
                    available.insert(slot);
            }
            if (end == std::string::npos)
                break;
            at = end + 1;
        }
        auto allocate = [&]()
        {
            Require(!available.empty(), "No remaining host pedestrian slots");
            return available.extract(available.begin()).value();
        };
        std::map<std::string, Bytes> skins;
        std::set<std::string> seen;
        std::map<size_t, std::pair<size_t, std::string>, std::greater<>> changes;
        CImgArchive archive(models / "models/gta3.img");
        std::ifstream roster(models / ".install/roster.tsv");
        std::string row, outfits, characters;
        Require(std::getline(roster, row) && row.starts_with("type\tslot\tname\tclass\t"), "Bad LCS model roster");
        unsigned outfitsCount = 0;
        while (std::getline(roster, row))
        {
            std::istringstream input(row);
            std::string fields[8];
            for (auto& field : fields)
                Require(bool(std::getline(input, field, '\t')), "Bad LCS model row");
            const bool extra = fields[0] == "extra";
            if (!extra && !(fields[0] == "mdl" && fields[3] == "ped"))
                continue;
            poll();
            auto data = archive.ReadModel(fields[7]);
            auto name = fields[2];
            for (char& c : name)
                if (c >= 'A' && c <= 'Z')
                    c += 32;
            int slot;
            if (extra)
            {
                const auto frames = tRwSection::Find(tRwSection::Find(data, 16), 14);
                // Cinematic clumps do not share the 24-node gameplay skeleton.
                if (Word(tRwSection::Find(frames, 1), 0) != 25 || !seen.insert(name).second)
                    continue;
                data = CPedSkin().Convert(data);
                if (name.starts_with("plr") && name.find_first_not_of("0123456789", 3) == std::string::npos)
                {
                    slot = 8 + (name.size() == 3 ? 1 : std::stoi(name.substr(3)));
                    Require(slot >= 9 && slot <= 24, "Invalid LCS outfit");
                    outfits += name + " " + std::to_string(slot) + "\r\n";
                    ++outfitsCount;
                }
                else
                {
                    slot = allocate();
                    auto upper = name;
                    for (char& c : upper)
                        if (c >= 'a' && c <= 'z')
                            c -= 32;
                    characters += "extra " + upper + " " + std::to_string(slot) + "\r\n";
                }
            }
            else
            {
                slot = allocate();
                characters += "ped " + fields[1] + " " + std::to_string(slot) + "\r\n";
            }
            const auto key = slot <= 24 ? "lc" + name : "lcp" + std::to_string(slot);
            Require(skins.emplace(key + ".dff", std::move(data)).second && lines.contains(slot),
                    "Invalid LCS host slot");
            const auto [pos, size] = lines.at(slot);
            auto ide = std::to_string(slot) + ", " + key + ", lct" + fields[5] +
                       ", CIVMALE, STAT_SENSIBLE_GUY, man, 0, 0, "
                       "man, 1,4, PED_TYPE_GEN, VOICE_GEN_MALE01, VOICE_GEN_MALE01";
            Require(changes.emplace(pos, std::pair{size, std::move(ide)}).second, "Reused LCS pedestrian slot");
        }
        Require(outfitsCount == 16 && skins.size() == 166, "Incomplete LCS gameplay roster");
        auto peds = text;
        for (const auto& [at, change] : changes)
            peds.replace(at, change.first, change.second);
        Directories(output, "data");
        Directories(output, "models");
        Write(output / "data/peds.ide", AsBytes(peds));
        Write(output / "data/outfits.tsv", AsBytes(outfits));
        Write(output / "data/pedmodels.tsv", AsBytes(characters));
        Write(output / "models/lcplayer.img", CImgArchive::Pack(skins));
    }
} // namespace stories::install
