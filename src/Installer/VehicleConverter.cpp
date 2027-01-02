#include "Installer/VehicleConverter.h"
#include "Installer/SoundBank.h"
#include "Installer/CollisionConverter.h"
#include <iomanip>
#include <locale>

namespace stories::install
{
    namespace
    {
        // The package clump builder appends the scaled PS2 wheel as the last
        // geometry of each four-wheel LCS car. Measure in the rolling plane.
        double WheelDiameter(View dff)
        {
            auto chunk = [](View data, u32 type, bool last = false)
            {
                View found;
                while (!data.empty())
                {
                    const auto length = Word(data, 4);
                    Require(data.size() >= 12 && length <= data.size() - 12, "Invalid vehicle RW chunk");
                    if (Word(data, 0) == type)
                    {
                        found = data.subspan(12, length);
                        if (!last)
                            break;
                    }
                    data = data.subspan(12 + length);
                }
                Require(!found.empty(), "Missing vehicle RW chunk");
                return found;
            };
            const auto geometry = chunk(chunk(chunk(dff, 16), 26), 15, true);
            const auto mesh = chunk(geometry, 1);
            const auto flags = Word(mesh, 0), faces = Word(mesh, 4), count = Word(mesh, 8);
            const Size start = 16ull + count * (8ull * ((flags >> 16) & 255) + (flags & 8 ? 4 : 0)) + 8ull * faces;
            Require(count && !(flags & 0x1000000) && Word(mesh, 12) == 1 &&
                        start + 24 + 12ull * count <= mesh.size() && Word(mesh, start + 16),
                    "Invalid wheel geometry");
            double radius = 0;
            for (u32 i = 0; i < count; ++i)
            {
                const auto point = start + 24 + 12 * i;
                const double y = std::bit_cast<float>(Word(mesh, point + 4));
                const double z = std::bit_cast<float>(Word(mesh, point + 8));
                Require(std::isfinite(y) && std::isfinite(z), "Non-finite wheel vertex");
                radius = std::max(radius, std::hypot(y, z));
            }
            Require(radius > .05 && radius < 2., "Invalid tire envelope");
            return radius * 2.;
        }

        template <typename Select, typename Process>
        void ProcessImage(const fs::path& path, Select select, Process process, const std::function<void()>& poll)
        {
            std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
            const Size length = fs::file_size(path);
            Bytes index(8);
            Require(file.read(reinterpret_cast<char*>(index.data()), 8) && NameAt(index, 0, 4) == "VER2",
                    "Invalid Stories IMG");
            const u32 count = Word(index, 4);
            Require(count && count <= 65535 && 8 + count * 32 <= length, "Invalid IMG directory");
            index.resize(count * 32);
            Require(bool(file.read(reinterpret_cast<char*>(index.data()), index.size())),
                    "Truncated IMG directory");
            unsigned processed = 0;
            for (u32 row = 0; row < index.size(); row += 32)
            {
                const auto name = NameAt(index, row + 8, 24);
                if (!select(name))
                    continue;
                poll();
                const Size offset = 2048ull * Word(index, row);
                const auto sectors = Word(index, row + 4);
                Require(sectors && sectors <= 65535 && offset >= 8 + index.size() &&
                            offset + sectors * 2048 <= length,
                        "Invalid staged IMG member " + name);
                Bytes data(sectors * 2048);
                file.seekg(offset);
                Require(bool(file.read(reinterpret_cast<char*>(data.data()), data.size())), "Invalid IMG payload");
                if (process(name, data))
                {
                    file.seekp(offset);
                    Require(bool(file.write(reinterpret_cast<const char*>(data.data()), data.size())),
                            "Cannot write IMG payload");
                }
                ++processed;
            }
            file.close();
            Require(processed && file, "Incomplete staged IMG");
        }
    } // namespace

    void FinalizeVehiclePackage(const fs::path& work, bool lcs, const std::function<void()>& poll)
    {
        ProcessImage(
            work / "models/full/world.img", [](const auto& name) { return name.ends_with(".col"); },
            [](const auto&, Bytes& data)
            {
                ConvertWorldSurfaces(data);
                return true;
            },
            poll);
        if (!lcs)
        {
            // Process the final private clumps, after the worker has installed
            // the PS2 collision records. Keep all sector positions unchanged.
            ProcessImage(
                work / "models/full/gta3.img",
                [](const auto& name) { return name == "vs251.dff" || name == "vs181.dff"; },
                [](const auto& name, Bytes& data)
                {
                    return ConvertMovingParts(data, name == "vs251.dff" ? 530 : 486);
                },
                poll);
            return;
        }
        const auto path = work / "data/slots/vehicles.ide";
        std::ifstream input(path);
        std::vector<std::string> lines;
        std::map<std::string, size_t> wheels;
        for (std::string line; std::getline(input, line);)
        {
            auto fields = line;
            std::replace(fields.begin(), fields.end(), ',', ' ');
            std::istringstream row(fields);
            std::string id, name, texture, type;
            if (row >> id >> name >> texture >> type && type == "car")
                Require(wheels.emplace(name + ".dff", lines.size()).second, "Duplicate LCS car");
            lines.push_back(line);
        }
        input.close();
        Require(wheels.size() == 62, "Incomplete LCS wheel table");
        ProcessImage(
            work / "models/slots/gta3.img", [&](const auto& name) { return wheels.contains(name); },
            [&](const auto& name, Bytes& mesh)
            {
                auto& line = lines.at(wheels.at(name));
                auto first = line.begin();
                for (unsigned i = 0; i < 12; ++i)
                {
                    first = std::find(first, line.end(), ',');
                    Require(first != line.end(), "Invalid LCS wheel row");
                    ++first;
                }
                const auto last = line.rfind(',');
                Require(last > size_t(first - line.begin()) && last != std::string::npos, "Invalid LCS axle");
                std::ostringstream size;
                size.imbue(std::locale::classic());
                size << std::setprecision(9) << WheelDiameter(mesh);
                line.replace(first, line.begin() + last, " " + size.str() + ", " + size.str());
                wheels.erase(name);
                return false;
            },
            poll);
        Require(wheels.empty(), "Missing LCS wheel models");
        std::ofstream out(path);
        for (const auto& line : lines)
            out << line << "\n";
        out.close();
        Require(bool(out), "Cannot publish LCS wheel table");
    }

    Bytes ConvertTyreLimits(CISOReader& disc, bool lcs)
    {
        // The wheelbase uses the rubber row of the symmetric 6x6 GAME.DTZ table.
        const auto game = disc.GameData();
        const auto table = Word(game, lcs ? 172 : 176);
        Require(table && table <= game.size() - 36 * sizeof(float), "Invalid PS2 surface table");
        for (unsigned i = 0; i < 6; ++i)
        {
            const auto bits = Word(game, table + 4 * i);
            const float grip = std::bit_cast<float>(bits);
            Require(bits == Word(game, table + 24 * i) && std::isfinite(grip) && grip > 0.f,
                    "Invalid PS2 tyre adhesion");
        }
        return Bytes(game.begin() + table, game.begin() + table + 24);
    }

    Bytes ConvertVehiclePhysics(CISOReader& disc, bool lcs)
    {
        const auto game = disc.GameData();
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out.precision(9);
        out << (lcs ? "SLUS-21423" : "SLUS-21590") << " 1\n";
        auto floats = [&](unsigned address, unsigned count)
        {
            for (unsigned i = 0; i < count; ++i)
            {
                const float value = std::bit_cast<float>(Word(game, address + 4 * i));
                Require(std::isfinite(value), "Invalid PS2 vehicle dynamics");
                out << ' ' << value;
            }
        };
        // LCS owns contiguous tables, VCS keeps pointers in CVehicleModelInfo.
        const unsigned base = lcs ? Word(game, 168) + 32 : 0;
        const unsigned bikes = base + 81 * 240, flying = bikes + 7 * 68 + 4, boats = flying + 6 * 112;
        for (unsigned id = lcs ? 0 : 170; id < (lcs ? 81u : 281u); ++id)
        {
            const unsigned model = lcs ? 0 : Word(game, Word(game, 60) + id * 4);
            const unsigned h = lcs ? base + id * 240 : Word(game, model + 0x38);
            Require(h && h <= game.size() - (lcs ? 240 : 224) &&
                        (lcs ? Word(game, h + 16) == id : model && game[model + 16] == 6),
                    "Invalid handling source");
            out << id;
            floats(h + (lcs ? 24 : 0x98), 1);
            floats(h + (lcs ? 32 : 0xa0), 3);
            out << ' ' << Word(game, h + (lcs ? 48 : 0xb0)) << ' ' << (lcs ? unsigned(game[h + 164]) : 0u);
            floats(h + (lcs ? 184 : 0x74), 6);
            floats(h + (lcs ? 212 : 0x8c), 1);
            out << ' ' << Word(game, h + (lcs ? 216 : 0x90)) << ' ' << Word(game, h + 0xd0)
                << ' ' << (lcs ? 0u : Word(game, h + 0xcc)) << ' ' << unsigned(game[h + (lcs ? 220 : 0x94)])
                << ' ' << unsigned(game[h + (lcs ? 221 : 0x95)]);
            if (lcs)
                floats(h + 56, 18);
            const unsigned bike = lcs ? (id >= 65 && id <= 71 ? bikes + (id - 65) * 68 + 4 : 0)
                                      : Word(game, model + 0x3c);
            const unsigned flight = lcs ? (id >= 75 ? flying + (id - 75) * 112 + 4 : 0)
                                        : Word(game, model + 0x40);
            if (bike)
            {
                Require(!lcs || Word(game, bike - 4) == id, "Unexpected bike handling order");
                out << " BIKE";
                floats(bike, 15);
            }
            if (flight)
            {
                Require(!lcs || Word(game, flight - 4) == id, "Unexpected flight handling order");
                out << " FLIGHT";
                floats(flight, 12);
                floats(flight + (lcs ? 60 : 48), 3);
                floats(flight + (lcs ? 76 : 64), 3);
            }
            if (lcs && id >= 72 && id <= 74)
            {
                // The first water record carries the legacy ID 32. The LCS
                // handling manager indexes these three records by table order.
                const auto water = boats + (id - 72) * 96;
                Require(Word(game, water) == (id == 72 ? 32u : id), "Unexpected LCS hull order");
                out << " BOAT";
                floats(water + 4, 8);
                floats(water + 48, 3);
                floats(water + 64, 3);
            }
            else if (!lcs && (Word(game, h + 0xd0) & 0x08000000))
            {
                // VCS also has a non-boat with a populated water pointer.
                const auto water = Word(game, model + 0x44);
                Require(water != 0, "Missing VCS hull");
                out << " BOAT";
                floats(water, 11);
                floats(water + 48, 3);
                if (const auto lean = Word(game, model + 0x48))
                {
                    out << " JETSKI";
                    floats(lean, 3);
                }
            }
            out << '\n';
        }
        return AsBytes(out.str());
    }

    // SLUS-21590 CVehicleModelInfo stores padded XYZ vectors. Other chassis use different slots.
    static constexpr struct tDummy
    {
        const char* name;
        u32 offset;
    } Dummies[] = {{"headlights", 0x60},
                   {"taillights", 0x70},
                   {"ped_frontseat", 0xa0},
                   {"ped_backseat", 0xb0},
                   {"exhaust", 0xc0}};
    static constexpr char VehicleHash[] = "fa3fcb604666101affd2f10332cd480d1691d79f3492a0805545e17d28c2395a";

    static void Append(Bytes& bytes, u32 value)
    {
        const auto p = bytes.size();
        bytes.resize(p + 4);
        memcpy(bytes.data() + p, &value, 4);
    }

    // The supplementary vehicle table keeps PS2 slots separate from SA vehicles.ide.
    static void UpgradeVehicleIde(CGameInstaller& installer, View game, u32 table)
    {
        // Only migrate the unmodified pre-config roster. A custom IDE must
        // remain intact, including any intentional SA compatibility choices.
        const auto path = installer.m_Root / "data/vehicles.ide";
        if (!fs::is_regular_file(path))
            return;
        auto bytes = SmallFile(path);
        if (Hash256(bytes) != "33b2418fc3aa79ef0cf48aa62f8f6f1fd21165ef6e82022f90a1ed976a21cf8c")
            return;
        std::istringstream input(std::string(bytes.begin(), bytes.end()));
        std::ostringstream updated;
        unsigned count = 0;
        for (std::string line; std::getline(input, line);)
        {
            const auto start = line.find(",vcs");
            if (start != std::string::npos)
            {
                const int id = std::stoi(line.substr(start + 4));
                Require(id >= 170 && id <= 280, "invalid VCS IDE model");
                const auto p = Word(game, table + 4 * id);
                Require(p && p <= game.size() - 0x276 && game[p + 16] == 6, "invalid VCS IDE source");
                static constexpr const char* classes[] = {
                    "normal", "poorfamily", "richfamily",  "executive",  "worker",      "big",        "taxi",
                    "moped",  "motorbike",  "leisureboat", "workerboat", "leisureboat", "leisureboat"};
                const auto group = game[p + 0x275];
                std::istringstream row(line);
                line.clear();
                unsigned i = 0;
                for (std::string value; std::getline(row, value, ','); ++i)
                {
                    if (i == 5)
                        value = NameAt(game, p + 0x158, 8);
                    if (i == 7)
                        value = group < std::size(classes) ? classes[group] : "ignore";
                    if (i == 8)
                        value = std::to_string(game[p + 0x272]);
                    if (i)
                        line += ',';
                    line += value;
                }
                Require(i >= 11, "truncated VCS IDE row");
                ++count;
            }
            updated << line << '\n';
        }
        Require(count == 109, "incomplete VCS IDE upgrade");
        installer.Put("data/vehicles.ide", AsBytes(updated.str()));
    }

    static size_t ActiveWeapons(View game)
    {
        // SLUS-21590 0x3324F4 installs the pair. 0x407120 uses its second table.
        const auto pair = Word(game, 0xc0);
        Require(pair && pair <= game.size() - 8, "bad weapon table pair");
        const auto active = Word(game, pair + 4);
        Require(active && active <= game.size() - 40 * 0x70, "bad weapon table");
        return active;
    }

    Bytes ConvertViceWeaponFields(CISOReader& disc)
    {
        const auto game = disc.GameData();
        const auto active = ActiveWeapons(game);
        std::ostringstream out;
        out.imbue(std::locale::classic());
        for (unsigned id = 0; id < 40; ++id)
        {
            // VCS puts flags first. Offset 108 is padding, unlike LCS.
            const auto p = active + id * 0x70;
            out << id << '\t' << i32(Word(game, p + 96)) << '\t' << i32(Word(game, p + 100))
                << '\t' << Word(game, p) << '\n';
        }
        return AsBytes(out.str());
    }

    static void ExtractConfig(CGameInstaller& installer, View game)
    {
        std::ostringstream weapons, handling, vehicles;
        for (auto* out : {&weapons, &handling, &vehicles})
        {
            out->imbue(std::locale::classic());
            *out << std::setprecision(std::numeric_limits<float>::max_digits10);
        }
        auto number = [&](size_t p)
        {
            const auto value = std::bit_cast<float>(Word(game, p));
            Require(std::isfinite(value), "invalid VCS configuration value");
            return value;
        };
        const auto active = ActiveWeapons(game);
        for (unsigned id = 0; id < 40; ++id)
        {
            const auto p = active + id * 0x70;
            weapons << id << ' ' << Word(game, p + 4) << ' ' << number(p + 8);
            for (auto offset : {12, 16, 20, 24, 96, 104})
                weapons << ' ' << i32(Word(game, p + offset));
            weapons << '\n';
        }
        const auto count = Word(game, 56), table = Word(game, 60);
        Require(count == 7941 && table && table <= game.size() - count * 4, "invalid vehicle model table");
        unsigned found = 0;
        for (u32 id = 0; id < count; ++id)
        {
            const auto p = Word(game, table + id * 4);
            Require(p <= game.size() - 17, "invalid model info");
            if (!p || game[p + 16] != 6)
                continue;
            Require(p <= game.size() - 0x276, "truncated vehicle model info");
            const auto h = Word(game, p + 0x38);
            Require(h && h <= game.size() - 0xd4, "invalid vehicle handling");
            vehicles << id << ' ' << NameAt(game, p + 0x158, 8) << ' ' << Word(game, p + 84) << ' '
                     << number(p + 88) << ' ' << number(p + 92) << ' ' << int16_t(Word(game, p + 0x270)) << ' '
                     << int(game[p + 0x272]) << ' ' << int(int8_t(game[p + 0x275])) << '\n';
            // Preserve the engine's 50 Hz physical units, including the
            // precomputed velocity and collision factors. No second conversion.
            handling << id;
            for (auto offset :
                 {0xbc, 0xc0, 0x48, 0x4c, 0x50, 0x54, 0x58, 0x60, 0x64, 0x68, 0x6c, 0x70, 0xc4, 0xc8})
                handling << ' ' << number(h + offset);
            handling << ' ' << int(game[h + 0x5c]) << ' ' << int(game[h + 0x5d]) << ' ' << int(game[h + 0x5e]);
            for (unsigned k = 0; k < 18; ++k)
                handling << ' ' << number(h + 4 * k);
            handling << '\n';
            ++found;
        }
        Require(found == 111, "incorrect US vehicle config count");
        installer.Put(WeaponConfig, AsBytes(weapons.str()));
        installer.Put(HandlingConfig, AsBytes(handling.str()));
        auto metadata = vehicles.str();
        std::replace(metadata.begin(), metadata.end(), ' ', '\t');
        installer.Put(VehicleConfig, AsBytes(metadata));
    }

    static Bytes ExtractVehicles(View game)
    {
        const u32 count = Word(game, 56), table = Word(game, 60);
        Require(count == 7941 && table <= game.size() - count * 4, "invalid vehicle table");
        auto result = AsBytes("VCD1");
        for (u32 id = 0; id < count; ++id)
        {
            const auto p = Word(game, table + id * 4);
            Require(p <= game.size() - 17, "invalid model pointer");
            if (!p || game[p + 16] != 6)
                continue;
            Require(p <= game.size() - 0xcc, "invalid vehicle pointer");
            const u32 chassis = Word(game, p + 84);
            Append(result, id);
            Append(result, chassis);
            if (!chassis)
                for (auto dummy : Dummies)
                    for (u32 axis : {0, 4, 8})
                        Append(result, Word(game, p + dummy.offset + axis));
        }
        Require(Hash256(result) == VehicleHash, "incorrect US vehicle source table");
        return result;
    }

    static size_t ChunkEnd(View bytes, size_t start, size_t limit, u32 kind)
    {
        Require(start <= limit && limit <= bytes.size() && limit - start >= 12 && Word(bytes, start) == kind &&
                    Word(bytes, start + 4) <= limit - start - 12,
                "invalid vehicle RW chunk");
        return start + 12 + Word(bytes, start + 4);
    }

    // The PS2 exports moving implements as ordinary CAR spheres. SA updates
    // only SURFACE_CAR_MOVINGCOMPONENT in the per-vehicle special COL model.
    // Keep this size preserving so earlier installations can be upgraded in
    // the streaming buffer without modifying a published IMG or its receipt.
    bool ConvertMovingParts(std::span<u8> dff, int role)
    {
        const bool lift = role == 530;
        if (!lift && role != 486)
            return false;
        const auto end = ChunkEnd(dff, 0, dff.size(), 16);
        const auto list = ChunkEnd(dff, 12, end, 1);
        const auto listEnd = ChunkEnd(dff, list, end, 14);
        const auto records = list + 12;
        auto ext = ChunkEnd(dff, records, listEnd, 1);
        const auto count = Word(dff, records + 12);
        Require(count && count <= 4096 && ext == records + 16 + count * 56, "Invalid implement frame list");
        size_t label = 0, pivot = 0;
        for (u32 i = 0; i < count; ++i)
        {
            const auto next = ChunkEnd(dff, ext, listEnd, 3);
            for (auto p = ext + 12; p < next;)
            {
                const auto type = Word(dff, p);
                const auto stop = ChunkEnd(dff, p, next, type);
                if (type == 0x253f2fe)
                {
                    const auto name = NameAt(dff, p + 12, stop - p - 12);
                    if (name == "misc_a")
                        return false;
                    if (name == (lift ? "forks1" : "boot1_dummy"))
                    {
                        Require(!label, "Duplicate implement pivot");
                        label = p + 12;
                        pivot = records + 16 + i * 56;
                    }
                }
                p = stop;
            }
            ext = next;
        }
        if (!label)
            return false;
        auto coord = [&](size_t at) { return std::bit_cast<float>(Word(dff, at)); };
        const float forward = coord(pivot + 40);
        const float height = coord(pivot + 44);
        // The two blade rails reach behind the centre of the fork frame.
        // The dozer bucket is entirely ahead of the arm hinge.
        const float heel = forward - (lift ? .5f : 0.f);
        size_t col = 0;
        for (auto pos = listEnd; pos < end;)
        {
            const auto type = Word(dff, pos);
            const auto next = ChunkEnd(dff, pos, end, type);
            if (type == 3)
                for (auto p = pos + 12; p < next;)
                {
                    const auto kind = Word(dff, p);
                    const auto stop = ChunkEnd(dff, p, next, kind);
                    if (kind == 0x253f2fa)
                    {
                        col = p + 12;
                        Require(stop - col >= 120 && NameAt(dff, col, 4) == "COL3" &&
                                    Word(dff, col + 4) == stop - col - 8, "Invalid implement collision");
                    }
                    p = stop;
                }
            pos = next;
        }
        Require(col, "Missing implement collision");
        const auto spheres = Word(dff, col + 72) & 65535;
        const auto first = Word(dff, col + 84);
        Require(first >= 116 && first + 20ull * spheres <= Word(dff, col + 4) + 4ull,
                "Invalid implement spheres");
        std::vector<size_t> contacts;
        for (u32 i = 0; i < spheres; ++i)
        {
            const auto sphere = col + 4 + first + 20 * i;
            if (dff[sphere + 16] == 63 && coord(sphere + 4) >= heel && coord(sphere + 8) < height)
                contacts.push_back(sphere);
        }
        Require(contacts.size() == 6, "Unexpected implement contact layout");
        for (auto sphere : contacts)
            dff[sphere + 16] = 65;
        std::fill_n(dff.data() + label, lift ? 6 : 11, 0);
        memcpy(dff.data() + label, "misc_a", 6);
        return true;
    }

    // Append new frames at the end of the list so every existing atomic retains its index.
    // Do not reserialize geometry, collision, existing pivots or the forklift's adjusted attachments.
    static bool RestoreFrames(Bytes& mesh, View positions)
    {
        const auto end = ChunkEnd(mesh, 0, mesh.size(), 16);
        const auto list = ChunkEnd(mesh, 12, end, 1);
        const auto listEnd = ChunkEnd(mesh, list, end, 14);
        const auto records = list + 12;
        const auto ext = ChunkEnd(mesh, records, listEnd, 1);
        const auto count = Word(mesh, records + 12);
        Require(count && count <= 4096 && ext == records + 16 + count * 56, "invalid vehicle frame count");
        std::set<std::string> names;
        auto cursor = ext;
        for (u32 i = 0; i < count; ++i)
        {
            const auto next = ChunkEnd(mesh, cursor, listEnd, 3);
            for (size_t p = cursor + 12; p < next;)
            {
                const auto type = Word(mesh, p);
                const auto stop = ChunkEnd(mesh, p, next, type);
                if (type == 0x253f2fe)
                {
                    const auto name = NameAt(mesh, p + 12, stop - p - 12);
                    if (name == "ped_frontseat")
                    {
                        const auto seat = records + 16 + i * 56 + 36;
                        bool valid = false;
                        for (u32 axis : {0, 4, 8})
                        {
                            const auto value = std::bit_cast<float>(Word(mesh, seat + axis));
                            Require(std::isfinite(value) && std::abs(value) < 100, "invalid driver seat position");
                            valid |= value != 0.f;
                        }
                        Require(valid, "empty driver seat position");
                    }
                    if (!names.insert(name).second)
                        Require(name != "ped_frontseat" && name != "ped_backseat", "duplicate vehicle seat");
                }
                p = stop;
            }
            cursor = next;
        }
        Require(cursor == listEnd, "invalid vehicle frame extensions");
        Bytes frames, extensions;
        const auto version = Word(mesh, records + 8);
        for (auto dummy : Dummies)
        {
            if (positions.empty())
                break;
            const auto xyz = positions.first(12);
            positions = positions.subspan(12);
            if (names.contains(dummy.name) || !(Word(xyz, 0) | Word(xyz, 4) | Word(xyz, 8)))
                continue;
            for (u32 i = 0; i < 9; ++i)
                Append(frames, std::bit_cast<u32>(i % 4 ? 0.f : 1.f));
            frames.insert(frames.end(), xyz.begin(), xyz.end());
            Append(frames, 0); // Parent is the root, whose axes match the PS2 chassis.
            Append(frames, 0);
            const auto n = u32(strlen(dummy.name));
            for (u32 word : {3u, 12 + n, version, 0x253f2feu, n, version})
                Append(extensions, word);
            extensions.insert(extensions.end(), dummy.name, dummy.name + n);
            names.insert(dummy.name);
        }
        Require(names.contains("ped_frontseat"), "vehicle has no driver attachment");
        if (frames.empty())
            return false;
        Require(std::all_of(mesh.begin() + end, mesh.end(), [](u8 b) { return !b; }), "unknown vehicle trailer");
        auto grow = [&](size_t at, u32 increment)
        {
            const auto value = Word(mesh, at) + increment;
            memcpy(mesh.data() + at, &value, 4);
        };
        grow(records + 12, frames.size() / 56);
        grow(records + 4, frames.size());
        grow(list + 4, frames.size() + extensions.size());
        grow(4, frames.size() + extensions.size());
        mesh.resize(end);
        mesh.insert(mesh.begin() + listEnd, extensions.begin(), extensions.end());
        mesh.insert(mesh.begin() + ext, frames.begin(), frames.end());
        mesh.resize((mesh.size() + 2047) / 2048 * 2048);
        return true;
    }

    static std::map<std::string, View> BindVehicles(const fs::path& root, View source)
    {
        std::map<u32, View> vehicles;
        for (size_t p = 4; p < source.size();)
        {
            const auto id = Word(source, p);
            const auto size = Word(source, p + 4) ? 0 : 12 * std::size(Dummies);
            vehicles.emplace(id, source.subspan(p + 8, size));
            p += 8 + size;
        }
        std::map<u32, u32> slots;
        std::set<u32> seen;
        std::ifstream mappings(root / "data/models.tsv");
        u32 id, slot;
        std::string kind;
        while (mappings >> id >> slot >> kind)
            if (kind == "vehicle")
                Require(vehicles.contains(id) && seen.insert(id).second && slots.emplace(slot, id).second,
                        "bad VCS vehicle mapping");
        Require(slots.size() == 109, "incomplete VCS vehicle mappings");
        std::map<std::string, View> models;
        std::ifstream ide(root / "data/vehicles.ide");
        for (std::string line; std::getline(ide, line);)
        {
            std::replace(line.begin(), line.end(), ',', ' ');
            std::istringstream row(line);
            std::string model, txd;
            if (!(row >> slot >> model >> txd) || !slots.contains(slot))
                continue;
            id = slots.at(slot);
            Require(txd == "vcs" + std::to_string(id) && models.emplace(model + ".dff", vehicles.at(id)).second,
                    "mismatched VCS vehicle IDE");
            slots.erase(slot);
        }
        Require(slots.empty(), "missing VCS vehicle IDE entry");
        return models;
    }

    // Move only receipt-matched decoder output. The live SA handling file and
    // native vehicles.ide are separate resources and never enter this transaction.
    void MigrateVehicleTables(CGameInstaller& installer, bool lcs)
    {
        const auto& root = installer.m_Root;
        const auto receipt = lcs ? ".install/lcs.lst" : ReceiptPath;
        if (!fs::exists(root / receipt) ||
            !fs::exists(root / (lcs ? "data/handling.tsv" : "data/vcs/handling.cfg")))
            return;
        Safe(root / ".install");
        Safe(root / receipt);
        Safe(root / "data");
        if (!lcs)
            Safe(root / "data/vcs");
        const auto bytes = SmallFile(root / receipt);
        std::string inventory(bytes.begin(), bytes.end());
        if (!lcs && !inventory.starts_with(std::string(revision) + "\n"))
            return;
        CGameInstaller migration(root, installer.m_Progress, installer.m_Cancelled);
        migration.m_Work = root / ".install/vehicle-layout";
        Directories(root, ".install/vehicle-layout");
        std::map<std::string, std::string> old;
        auto move = [&](const std::string& original, const std::string& target)
        {
            Safe(root / original);
            auto data = SmallFile(root / original);
            const auto hash = Hash256(data);
            const auto size = std::to_string(data.size());
            const auto line =
                lcs ? "tables " + hash + " " + size + " " + original : original + " " + size + " " + hash;
            const auto at = inventory.find(line + "\n");
            Require(at != std::string::npos, "Modified legacy table " + original);
            if (target == VehicleConfig)
                std::replace(data.begin(), data.end(), ' ', '\t');
            migration.Put(target, data);
            if (!lcs)
                inventory.replace(at, line.size(), target + " " + size + " " + Hash256(data));
            old.emplace(original, hash);
        };
        if (lcs)
            move("data/handling.tsv", HandlingConfig);
        else
        {
            move("data/vcs/vehicles.ide", VehicleConfig);
            move("data/vcs/weapon.dat", WeaponConfig);
            move("data/vcs/vehaudio.dat", VehicleAudio);
            move("data/vcs/handling.cfg", HandlingConfig);
            migration.m_bConsent = true; // Only the validated, backed-up installer receipt.
            migration.Put(receipt, Bytes(inventory.begin(), inventory.end()));
        }
        Require(SmallFile(root / receipt) == bytes, "Inventory changed during migration");
        migration.Publish(
            [&]
            {
                if (!lcs)
                    Require(Ready(root, installer.m_Cancelled), "Migrated VCS inventory does not match");
            });
        auto backup = fs::path(".backups") / ("layout-" + std::to_string(GetTickCount64()));
        for (const auto& [name, hash] : old)
        {
            Require(Hash256(SmallFile(root / name)) == hash, "Table changed during migration");
            Directories(root, backup / fs::path(name).parent_path());
            fs::rename(root / name, root / backup / name);
        }
        if (!lcs && fs::is_empty(root / "data/vcs"))
            fs::remove(root / "data/vcs");
    }

    void InstallVehicles(CGameInstaller& installer)
    {
        const auto game = installer.Source().GameData();
        ExtractConfig(installer, game);
        installer.Put(VehicleSource, ExtractVehicles(game));
    }

    // Only the isolated legacy converter test uses the old development IMG layout.
    // A missing native roster index must always be reconstructed from the disc.
    void StageLegacyVehicles(CGameInstaller& installer)
    {
        const auto& root = installer.m_Root;
        const auto source = SmallFile(root / VehicleSource);
        Require(Hash256(source) == VehicleHash, "invalid legacy vehicle source");
        if (fs::is_regular_file(root / DiscFileName))
        {
            const auto game = installer.Source().GameData();
            UpgradeVehicleIde(installer, game, Word(game, 60));
        }
        const auto path = root / "models/gta3.img";
        installer.Report("Checking vehicle attachments");
        auto models = BindVehicles(root, source);
        std::ifstream file(path, std::ios::binary);
        const auto length = fs::file_size(path);
        auto read = [&](size_t offset, size_t size)
        {
            Require(offset <= length && size <= length - offset, "truncated VCS roster");
            Bytes bytes(size);
            Require(bool(file.seekg(offset).read((char*)bytes.data(), size)), "cannot read VCS roster");
            return bytes;
        };
        auto header = read(0, 8);
        const auto count = Word(header, 4);
        Require(NameAt(header, 0, 4) == "VER2" && count && count <= 65535 && length <= 256 * 1024 * 1024,
                "bad VCS roster directory");
        auto dir = read(8, count * 32);
        Require(dir == SmallFile(root / "models/gta3.dir"), "VCS IMG/DIR mismatch");
        std::map<size_t, Bytes> changes;
        size_t cursor = (8 + dir.size() + 2047) / 2048;
        for (size_t p = 0; p < dir.size(); p += 32)
        {
            const auto sector = Word(dir, p), blocks = Word(dir, p + 4);
            Require(sector == cursor && blocks && blocks <= 65535 && (cursor + blocks) * 2048 <= length,
                    "invalid VCS roster extent");
            cursor += blocks;
            const auto name = NameAt(dir, p + 8, 24);
            if (auto model = models.extract(name))
            {
                installer.Report("Checking vehicle attachments");
                auto mesh = read(sector * 2048, blocks * 2048);
                if (RestoreFrames(mesh, model.mapped()))
                    changes.emplace(p, std::move(mesh));
            }
        }
        Require(models.empty() && cursor * 2048 == length, "incomplete VCS roster");
        if (changes.empty())
            return;

        // Keep the legacy fixture separate from the installed native archive and receipt.
        Require(installer.m_bConsent, "Backup required to repair models/gta3.img");
        Bytes image = read(0, Word(dir, 0) * 2048);
        image.reserve(length + 1024 * 1024);
        for (size_t p = 0; p < dir.size(); p += 32)
        {
            const auto offset = Word(dir, p) * 2048, size = Word(dir, p + 4) * 2048;
            const auto sector = u32(image.size() / 2048);
            auto bytes = changes.contains(p) ? std::move(changes.at(p)) : read(offset, size);
            const auto blocks = u32(bytes.size() / 2048);
            Require(blocks <= 65535, "oversized vehicle");
            memcpy(dir.data() + p, &sector, 4);
            memcpy(dir.data() + p + 4, &blocks, 4);
            image.insert(image.end(), bytes.begin(), bytes.end());
        }
        std::copy(dir.begin(), dir.end(), image.begin() + 8);
        installer.Put("models/gta3.img", image);
        installer.Put("models/gta3.dir", dir);
    }
} // namespace stories::install
