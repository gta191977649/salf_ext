#include "Installer/PackageTables.h"
#include "Installer/HandlingConverter.h"
#include <bit>
#include <cmath>
#include <charconv>
#include <sstream>

namespace stories::install
{
    namespace
    {
        void Write(const fs::path& root, const fs::path& name, View bytes)
        {
            Directories(root, name.parent_path());
            Safe(root / name);
            std::ofstream out(root / name, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            out.close();
            Require(bool(out), "Cannot stage " + name.string());
        }
    } // namespace

    // The SLUS-21423 text inventory preserves the shortest round-trip decimal
    // of the decoded value, including the fractional part of integral floats.
    std::string CPackageTables::Decimal(double value)
    {
        Require(std::isfinite(value), "Non-finite LCS table value");
        const auto magnitude = std::abs(value);
        const auto fmt = magnitude && (magnitude < 1e-4 || magnitude >= 1e16) ? std::chars_format::scientific
                                                                              : std::chars_format::fixed;
        char text[64];
        auto result = std::to_chars(text, text + sizeof(text), value, fmt);
        Require(result.ec == std::errc(), "Cannot format LCS table field");
        std::string number(text, result.ptr);
        if (fmt == std::chars_format::fixed && number.find('.') == std::string::npos)
            number += ".0";
        return number;
    }

    std::string CPackageTables::Real(View data, u32 pos)
    {
        return Decimal(std::bit_cast<float>(Word(data, pos)));
    }

    namespace
    {
        std::string RouteRow(View game, u32 at, u32 fields)
        {
            std::string row;
            for (u32 i = 0; i < fields; ++i)
            {
                if (i)
                    row += ' ';
                row += CPackageTables::Real(game, at + 4 * i);
            }
            return row + "\r\n";
        }
    } // namespace

    std::string CPackageTables::Route(View game, u32 route, u32 intervals)
    {
        Require(route && route <= game.size() && game.size() - route >= 20, "Invalid LCS transit route");
        const auto count = Word(game, route + 8) & 65535, points = Word(game, route + 12),
                   times = Word(game, route + 16);
        Require(count > 1 && count < 4096 && points <= game.size() && count <= (game.size() - points) / 16 &&
                    times <= game.size() && intervals < (game.size() - times) / 20 &&
                    std::bit_cast<float>(Word(game, route)) > 0 &&
                    std::bit_cast<float>(Word(game, route + 4)) > 0 &&
                    Word(game, times + intervals * 20 + 4) == Word(game, route + 4),
                "Invalid LCS timetable");
        std::string output = Real(game, route) + " " + Real(game, route + 4) + " " + std::to_string(count) + " " +
                             std::to_string(intervals) + "\r\n";
        for (u32 i = 0; i < count; ++i)
            output += RouteRow(game, points + 16 * i, 4);
        for (u32 i = 0; i < intervals; ++i)
            output += RouteRow(game, times + 20 * i + 4, 4);
        return output;
    }

    Bytes CPackageTables::Ferry(View game)
    {
        return AsBytes(Route(game, Word(game, Word(game, 200)), 9));
    }

    Bytes CPackageTables::Transit(View game)
    {
        std::string output;
        const auto tracks = Word(game, 204) + 112;
        for (unsigned line = 0; line < 2; ++line)
            output += Route(game, Word(game, tracks + line * 4), 4 * (3 + line) + 1);
        const auto ferry = Word(game, Word(game, 60) + 192 * 4);
        Require(ferry, "Missing ferry model");
        for (u32 i = 3; i < 8; ++i)
            output += RouteRow(game, ferry + 0x50 + 16 * i, 3);
        return AsBytes(output);
    }

    Bytes CPackageTables::Radio(const fs::path& audio, bool liberty)
    {
        std::vector<std::string> names;
        if (liberty)
            names = {"head", "double", "kjah", "rise", "lips", "mundo", "msx", "flash", "lcj", "lcfr"};
        else
        {
            std::ifstream input(audio / "radio.tsv");
            unsigned slot, size;
            for (std::string name; input >> slot >> name >> size;)
            {
                Require(slot == names.size() &&
                            name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") == std::string::npos,
                        "Invalid radio station name");
                names.push_back(name);
            }
            Require(names.size() == 9 && input.eof(), "Incomplete VCS station table");
        }
        std::string rows = "# Stream paths are relative to the AUDIO declaration.\r\nstations\r\n";
        auto stream =
            [&](unsigned id, const std::string& folder, const std::string& name, const std::string& key = "-")
        {
            const auto path = folder + "/" + name + ".vb";
            const auto size = fs::file_size(audio / path);
            Require(size && size <= INT32_MAX && size % 16384 == 0, "Invalid radio stream " + path);
            rows += std::to_string(id) + ", " + key + ", " + path + "\r\n";
        };
        for (unsigned i = 0; i < names.size(); ++i)
            stream(i, liberty ? "music" : "streams", names[i], "FEA_FM" + std::to_string(i));
        rows += "end\r\noff\r\n" + std::to_string(names.size()) + ", FEA_NON\r\nend\r\n";
        if (!liberty)
        {
            rows += "zones\r\n";
            unsigned index = 21;
            for (const auto* name :
                 {"AMB_BIKR", "CONSTRCT", "PHILCOL", "MALL_1", "MALL_2", "MALL_3", "MALL_4", "MALL_5", "CROWD"})
                stream(index++, "streams", name);
            rows += "end\r\n";
        }
        rows += "news\r\n";
        for (unsigned i = 0; i < (liberty ? 14u : 20u); ++i)
            stream(i + 33, liberty ? "news" : "streams",
                   liberty ? std::string("news_") + char('a' + i) : "NEWS_" + std::to_string(i + 1));
        rows += "end\r\n";
        return AsBytes(rows);
    }

    void CPackageTables::Convert(const fs::path& root, const fs::path& work, CISOReader& disc, bool liberty)
    {
        const auto game = disc.GameData();
        Write(work, "data/handling.cfg", CHandlingConverter(root, liberty, game).Convert());
        Write(work, "audio/config/radio.dat", Radio(root / "audio", liberty));
        if (liberty)
            Write(work, "data/paths/transit.dat", Transit(game));
    }
} // namespace stories::install
