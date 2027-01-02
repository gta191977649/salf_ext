#include "Installer/HandlingConverter.h"
#include "Installer/VehicleConverter.h"
#include <bit>
#include <charconv>
#include <cmath>
#include <sstream>

namespace stories::install
{
    namespace
    {
        std::vector<std::string> Lines(const fs::path& path)
        {
            std::ifstream input(path);
            Require(bool(input), "Missing handling input " + path.filename().string());
            std::vector<std::string> result;
            for (std::string line; std::getline(input, line);)
                result.push_back(std::move(line));
            return result;
        }

        std::vector<std::string> Fields(std::string line)
        {
            std::replace(line.begin(), line.end(), ',', ' ');
            std::istringstream input(line);
            std::vector<std::string> fields;
            for (std::string item; input >> item;)
                fields.push_back(std::move(item));
            return fields;
        }

        std::string DonorKey(const std::string& row)
        {
            if (row.empty() || !std::isalnum(static_cast<unsigned char>(row[0])))
                return {};
            return row.substr(0, row.find_first_of("\t "));
        }
    } // namespace

    CHandlingConverter::CHandlingConverter(const fs::path& root, bool liberty, View game)
        : m_Root(root), m_Liberty(liberty), m_Game(game)
    {
    }

    std::string CHandlingConverter::Format(double value)
    {
        Require(std::isfinite(value), "Invalid handling value");
        char text[48];
        auto end = std::to_chars(text, text + sizeof(text), value, std::chars_format::general, 9);
        Require(end.ec == std::errc(), "Cannot write handling field");
        return {text, end.ptr};
    }

    std::map<unsigned, std::string> CHandlingConverter::Donors() const
    {
        std::map<unsigned, std::string> slots, bindings;
        std::map<std::string, std::string> keys;
        auto root = m_Liberty ? m_Root.parent_path().parent_path() : m_Root;
        for (const auto& line : Lines(root / "data/vehicles.ide"))
        {
            auto f = Fields(line);
            if (f.size() < 6 || f[0].find_first_not_of("0123456789") != std::string::npos)
                continue;
            slots[std::stoul(f[0])] = f[4];
            keys.try_emplace(f[5], f[4]);
        }
        for (const auto& line : Lines(m_Root / (m_Liberty ? VehicleConfig : "data/models.tsv")))
        {
            auto f = Fields(line);
            if (m_Liberty)
            {
                if (f.size() > 5 && keys.contains(f[1]) && f[0] != "id")
                    bindings.try_emplace(std::stoul(f[5]), keys.at(f[1]));
            }
            else if (f.size() == 3 && f[2] == "vehicle")
                bindings.emplace(std::stoul(f[0]), slots.at(std::stoul(f[1])));
        }
        return bindings;
    }

    std::string CHandlingConverter::Watercraft(unsigned id, unsigned type, Row& row) const
    {
        Require(id < Word(m_Game, 56), "Invalid boat model");
        const auto info = Word(m_Game, Word(m_Game, 60) + 4 * id), general = Word(m_Game, info + 0x38),
                   water = Word(m_Game, info + 0x44);
        Require(info && general && water && (Word(m_Game, general + 0xd0) & 0x08000000), "Missing boat handling");
        auto value = [&](u32 at) { return Format(std::bit_cast<float>(Word(m_Game, at))); };
        for (unsigned i = 0; i < 3; ++i)
            row[4 + i] = value(general + 0xa0 + 4 * i);
        row[7] = std::to_string(Word(m_Game, general + 0xb0));
        // VCS omits SA's high-speed compression field.
        row[23] = "0";
        for (unsigned i = 0; i < 6; ++i)
            row[21 + i + (i >= 2)] = value(general + 0x74 + 4 * i);
        std::string boat = ";BOAT";
        for (unsigned i = 0; i < 14; ++i)
            boat += " " + value(water + 4 * (i + (i >= 11)));
        boat += "\r\n";
        if (type == 2)
        {
            const auto lean = Word(m_Game, info + 0x48);
            Require(lean, "Missing JetSki lean");
            boat += ";JETSKI " + value(lean) + " " + value(lean + 4) + " " + value(lean + 8) + "\r\n";
        }
        return boat;
    }

    Bytes CHandlingConverter::Convert() const
    {
        const auto original = Lines(m_Root.parent_path().parent_path() / "data/handling.cfg");
        std::map<std::string, Row> templates;
        std::set<std::string> free;
        for (const auto& line : original)
        {
            const auto key = DonorKey(line);
            if (key.empty())
                continue;
            auto row = Fields(line);
            Require(row.size() == 36 && templates.emplace(key, std::move(row)).second, "Bad SA handling template");
            free.insert(key);
        }
        Require(free.size() == 210, "Expected original SA handling.cfg");
        std::map<unsigned, unsigned> boats;
        if (!m_Liberty)
            for (const auto& line : Lines(m_Root / VehicleConfig))
            {
                const auto row = Fields(line);
                if (row.size() > 2 && (row[2] == "1" || row[2] == "2"))
                    boats.emplace(std::stoul(row[0]), std::stoul(row[2]));
            }
        const auto donors = Donors();
        for (const auto& [_, name] : donors)
            free.erase(name);
        std::map<std::string, std::string> mapped;
        for (const auto& line : Lines(m_Root / HandlingConfig))
        {
            auto fields = Fields(line);
            if (fields.empty() || fields[0] == "id")
                continue;
            Require(fields.size() == (m_Liberty ? 19 : 36), "Invalid Stories handling row");
            const auto source = std::stoul(fields[0]);
            const auto donor = donors.contains(source) ? donors.at(source) : std::string{};
            std::string key = donor;
            if (!templates.contains(key) || mapped.contains(key))
            {
                Require(!free.empty(), "Out of handling slots");
                key = *free.begin();
                free.erase(free.begin());
            }
            auto row = templates.at(templates.contains(donor) ? donor : key);
            auto number = [&](unsigned field)
            {
                double v;
                const auto& s = fields[field];
                const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
                Require(r.ec == std::errc() && r.ptr == s.data() + s.size() && std::isfinite(v),
                        "Invalid PS2 handling field");
                return v;
            };
            const unsigned start = m_Liberty ? 8 : 3;
            const auto drive = m_Liberty ? fields[5] : std::string(1, char(std::stoi(fields[15])));
            const auto engine = m_Liberty ? fields[6] : std::string(1, char(std::stoi(fields[16])));
            row[0] = key;
            row[1] = Format(number(1));
            row[2] = Format(number(2));
            row[8] = Format(number(m_Liberty ? 3 : 13));
            row[9] = Format(number(start + 8));
            row[10] = Format(number(start + 9));
            row[11] = fields[m_Liberty ? 7 : 17];
            row[12] = Format(number(start + 2) * 180);
            row[13] = Format(number(start) * 2500 * (drive == "4" ? 4 : 2) / .4);
            row[14] = Format(number(start + 1));
            row[15] = drive;
            row[16] = engine;
            row[17] = Format(number(start + 5) * 2500);
            row[18] = Format(number(start + 6));
            row[20] = Format(number(start + 7));
            row[29] = Format(number(m_Liberty ? 4 : 14) * number(1) / 2000);
            std::string block = ";STORIES " + fields[0] + " " + key + " " + Format(number(start + 2)) + " " +
                                Format(number(start + 3)) + " " + Format(number(start + 4)) + " " + row[11] +
                                "\r\n";
            if (boats.contains(source))
            {
                block += Watercraft(source, boats.at(source), row);
                boats.erase(source);
            }
            if (!m_Liberty)
                for (unsigned i = 18; i < 36; i += 9)
                {
                    block += ";GEARS";
                    for (unsigned j = 0; j < 9; ++j)
                        block += " " + fields[i + j];
                    block += "\r\n";
                }
            std::string text;
            for (const auto& f : row)
            {
                if (!text.empty())
                    text += '\t';
                text += f;
            }
            Require(text.size() <= 250, "Handling line exceeds SA limit");
            mapped.emplace(key, block + text);
        }
        Require(boats.empty() && mapped.size() == (m_Liberty ? 81 : 111), "Incomplete handling profiles");
        std::string output;
        for (const auto& line : original)
        {
            const auto key = DonorKey(line);
            output += (mapped.contains(key) ? mapped.at(key) : line) + "\r\n";
        }
        return AsBytes(output);
    }
} // namespace stories::install
