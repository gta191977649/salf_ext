#include "Installer/LcsTableConverter.h"
#include "Installer/PackageTables.h"
#include "Core/Story.h"
#include "Installer/ResourceDirectory.h"
#include "Installer/VehicleConverter.h"
#include "Installer/WaterConverter.h"
#include <bit>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace stories::install
{
    namespace
    {
        u32 Half(View data, u32 pos)
        {
            return Word(data, pos) & 0xffffu;
        }
    } // namespace

    CLcsTableConverter::CLcsTableConverter(CISOReader& disc, CGameInstaller& installer)
        : m_Disc(disc), m_Installer(installer), m_Game(disc.GameData())
    {
    }

    void CLcsTableConverter::Write(const std::string& name, const Bytes& data)
    {
        const std::string dest = name == "data/handling.tsv" ? HandlingConfig : name;
        m_Installer.Put(dest, data);
        m_Rows.emplace(name, "tables " + m_Installer.m_Expected.at(dest) + " " + std::to_string(data.size()) +
                                 " " + name + "\n");
    }

    void CLcsTableConverter::Zones()
    {
        const auto zones = Word(m_Game, 72);
        // Slot zero of each 56-byte CZone array describes the world bounds.
        struct tTable
        {
            const char* name;
            u32 pointer, count;
        };
        constexpr tTable tables[]{{"navig", 8, 20}, {"info", 12, 22}, {"map", 28, 104}};
        for (const auto& table : tables)
        {
            const auto start = Word(m_Game, zones + table.pointer), count = Half(m_Game, zones + table.count);
            Require(count && count <= 1024 && start <= m_Game.size() - count * 56, "Invalid LCS zone table");
            std::ostringstream out;
            out << "zone\r\n";
            for (u32 i = 1; i < count; ++i)
            {
                const auto at = start + 56 * i;
                out << NameAt(m_Game, at, 8) << '\t' << i32(Word(m_Game, at + 32));
                for (u32 p = 8; p < 32; p += 4)
                    out << '\t' << CPackageTables::Real(m_Game, at + p);
                out << '\t' << i32(Word(m_Game, at + 36)) << "\r\n";
            }
            out << "end\r\n";
            Write(std::string("data/") + table.name + ".zon", AsBytes(out.str()));
        }
    }

    void CLcsTableConverter::Paths()
    {
        // CPathFind has one contiguous node index, with car nodes first.
        const auto base = Word(m_Game, 32);
        const auto nodes = Word(m_Game, base), lanes = Word(m_Game, base + 4), links = Word(m_Game, base + 8);
        const auto costs = Word(m_Game, base + 12), refs = Word(m_Game, base + 16);
        const auto total = Word(m_Game, base + 20), cars = Word(m_Game, base + 24), peds = Word(m_Game, base + 28);
        const auto count = Half(m_Game, base + 34), carEdges = Half(m_Game, base + 36),
                   laneCount = Word(m_Game, base + 40);
        Require(total == cars + peds && total <= 16384 && cars <= total && carEdges <= count &&
                    carEdges == 2 * laneCount && laneCount <= count && lanes <= m_Game.size() - 12 * laneCount &&
                    costs <= m_Game.size() - count && nodes <= m_Game.size() - total * 20,
                "Invalid LCS traffic arrays");
        std::ostringstream roads, foot, edges;
        u32 cursor = 0;
        for (u32 i = 0; i < total; ++i)
        {
            const auto at = nodes + i * 20;
            const auto first = Half(m_Game, at + 12), size = m_Game[at + 16] & 15u;
            Require(first == cursor && first + size <= count, "Invalid LCS path adjacency");
            auto& out = i < cars ? roads : foot;
            out << i;
            for (u32 pos = 4; pos <= 8; pos += 2)
                out << '\t' << CPackageTables::Decimal(int16_t(Half(m_Game, at + pos)) / 8.0);
            out << '\t' << first << '\t' << size;
            for (u32 pos = 14; pos <= 18; ++pos)
                out << '\t' << unsigned(m_Game[at + pos]);
            out << "\r\n";
            for (; cursor < first + size; ++cursor)
            {
                const auto raw = Half(m_Game, links + 2 * cursor), dest = raw & 0x3fffu;
                const int lane = cursor < carEdges ? int(Half(m_Game, refs + 2 * cursor)) : -1;
                Require(dest < total && (dest < cars) == (i < cars) && lane < int(laneCount),
                        "Invalid LCS path edge");
                edges << i << '\t' << dest << '\t' << (raw >> 14) << '\t' << unsigned(m_Game[costs + cursor])
                      << '\t' << lane << "\r\n";
            }
        }
        Require(cursor == count, "Incomplete LCS paths");
        Write("data/paths/roads.dat", AsBytes(roads.str()));
        Write("data/paths/ped.dat", AsBytes(foot.str()));
        Write("data/paths/edges.tsv", AsBytes(edges.str()));
        Write("data/paths/lanes.bin", Bytes(m_Game.begin() + lanes, m_Game.begin() + lanes + laneCount * 12));
    }

    void CLcsTableConverter::Climate()
    {
        constexpr u32 samples = 8 * 24;
        const auto start = Word(m_Game, 176) + 640;
        Require(start <= m_Game.size() - 54 * samples, "Invalid LCS climate array");
        const auto raw = m_Game.subspan(start, 54 * samples);
        Write(".install/timecyc.bin", Bytes(raw.begin(), raw.end()));
        std::ostringstream out;
        for (unsigned weather = 0; weather < 8; ++weather)
            for (unsigned hour = 0; hour < 24; ++hour)
            {
                const unsigned index = hour * 8 + weather;
                for (unsigned k = 0; k < 54; ++k)
                {
                    if (k)
                        out << '\t';
                    if (k == 33 || k == 35)
                    {
                        out << int16_t(Half(raw, k * samples + 2 * index));
                        ++k;
                    }
                    else if (k == 27 || k == 28 || k == 29 || k == 37)
                        out << CPackageTables::Decimal(raw[k * samples + index] / 10.0);
                    else
                        out << unsigned(raw[k * samples + index]);
                }
                out << "\r\n";
            }
        Write("data/timecyc.dat", AsBytes(out.str()));
        Write("data/water.dat", ConvertWater(m_Game, eStory::LCS));
    }

    void CLcsTableConverter::Weapons()
    {
        for (u32 variant = 0; variant < 2; ++variant)
        {
            const auto table = Word(m_Game, Word(m_Game, 188) + 4 * variant);
            std::ostringstream out;
            for (u32 i = 0; i < 37; ++i)
            {
                const auto at = table + i * 112;
                out << i << '\t' << i32(Word(m_Game, at)) << '\t' << CPackageTables::Real(m_Game, at + 4);
                for (unsigned pos : {8, 12, 16, 20})
                    out << '\t' << Word(m_Game, at + pos);
                out << '\t' << i32(Word(m_Game, at + 96)) << '\t' << i32(Word(m_Game, at + 100)) << '\t'
                    << Word(m_Game, at + 104) << '\t' << Word(m_Game, at + 108) << "\r\n";
            }
            Write(variant ? "data/weapon_multi.dat" : "data/weapon.dat", AsBytes(out.str()));
        }
    }

    void CLcsTableConverter::Vehicles()
    {
        const auto game = m_Game;
        const auto palette = Word(game, 120) + 4, handling = Word(game, 168) + 32;
        Require(palette <= game.size() - 1024 && handling <= game.size() - 81 * 240, "Invalid LCS vehicle tables");
        std::ostringstream colors, physics, vehicles;
        colors << "col\r\n";
        for (u32 p = palette; p < palette + 1024; p += 4)
            colors << int(game[p]) << ", " << int(game[p + 1]) << ", " << int(game[p + 2]) << "\r\n";
        colors << "end\r\ncar\r\n";
        physics
            << "id\tmass\tturnMass\ttraction\tcollision\tdrive\tengine\tgears\tacceleration\tinertia\tmaxVelocity"
               "\tmaxAI\tmaxReverse\tbrake\tbias\tsteering\ttractionLoss\ttractionBias\tflags\r\n";
        for (u32 i = 0; i < 81; ++i)
        {
            const auto at = handling + i * 240;
            Require(Word(game, at + 16) == i && game[at + 130] <= 5, "Invalid LCS handling entry");
            physics << i;
            for (unsigned off : {0, 4, 8, 12})
                physics << '\t' << CPackageTables::Real(game, at + off);
            physics << '\t' << char(game[at + 128]) << '\t' << char(game[at + 129]) << '\t' << int(game[at + 130]);
            for (unsigned off : {132, 136, 140, 144, 148, 156, 160, 168, 172, 176})
                physics << '\t' << CPackageTables::Real(game, at + off);
            physics << '\t' << std::hex << std::setw(8) << std::setfill('0') << Word(game, at + 208) << std::dec
                    << "\r\n";
        }
        vehicles << "id\tkey\ttype\twheelScale\twheelID\thandlingID\tdoors\tclass\tfrequency\r\n";
        const auto count = Word(game, 56), table = Word(game, 60);
        for (u32 i = 0; i < count; ++i)
        {
            const auto at = Word(game, table + 4 * i);
            if (!at || (Word(game, at + 16) & 255) != 6)
                continue;
            const auto config = Half(game, at + 66);
            Require(at <= game.size() - 385 && config < 81 && game[at + 384] <= 8, "Invalid LCS vehicle");
            vehicles << i << '\t' << NameAt(game, at + 46, 8) << '\t' << Word(game, at + 56) << '\t'
                     << CPackageTables::Real(game, at + 60) << '\t' << int16_t(Half(game, at + 64)) << '\t'
                     << config << '\t' << int(game[at + 68]) << '\t' << int(int8_t(game[at + 69])) << '\t'
                     << Half(game, at + 72) << "\r\n";
            if (const auto n = game[at + 384])
            {
                colors << "lcm" << i;
                for (u32 j = 0; j < n; ++j)
                    colors << ", " << int(game[at + 368 + j]) << ", " << int(game[at + 376 + j]);
                colors << "\r\n";
            }
        }
        colors << "end\r\n";
        Write("data/vehicles.tsv", AsBytes(vehicles.str()));
        Write("data/handling.tsv", AsBytes(physics.str()));
        Write("data/carcols.dat", AsBytes(colors.str()));
    }

    std::string CLcsTableConverter::Convert()
    {
        const auto& profile = GetStoryProfile(eStory::LCS);
        const auto script = m_Disc.Read(m_Disc.Find(profile.script));
        Require(Hash256(script) == profile.digest, "Unexpected LCS MAIN.SCM");
        Write("data/main.scm", script);
        Write("data/script/missions.sha256", MissionDigests(script, eStory::LCS));
        const CResourceDirectory directory(m_Disc, eStory::LCS);
        Write(".install/streams.tsv", directory.Verify([&] { m_Installer.Report("Indexing LCS streams"); }));
        const auto gxt = m_Disc.Read(m_Disc.Find("TEXT/ENGLISH.GXT"));
        Require(NameAt(gxt, 0, 4) == "TABL" && !(Word(gxt, 4) % 12), "Invalid LCS text index");
        Write("text/english.gxt", gxt);
        Write("data/train.dat", m_Disc.Read(m_Disc.Find("DATA/TRAIN.DAT")));
        Write("data/train2.dat", m_Disc.Read(m_Disc.Find("DATA/TRAIN2.DAT")));
        Zones();
        Paths();
        Climate();
        Weapons();
        Vehicles();
        std::string result;
        for (const auto& [name, row] : m_Rows)
            result += row;
        return result;
    }
} // namespace stories::install
