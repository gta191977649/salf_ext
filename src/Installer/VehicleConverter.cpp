#include "Installer/VehicleConverter.h"
#include "Installer/TimeCycleConverter.h"

namespace vcs::install
{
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

    static Bytes ExtractVehicles(CISOReader& disc)
    {
        const auto game = ReadGameData(disc);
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

    void InstallVehicles(CGameInstaller& installer)
    {
        const auto& root = installer.m_Root;
        const auto cache = root / VehicleSource;
        auto source = fs::is_regular_file(cache) ? SmallFile(cache) : Bytes{};
        if (source.empty() || Hash256(source) != VehicleHash)
        {
            source = ExtractVehicles(installer.Source());
            installer.Put(VehicleSource, source);
        }
        const auto path = root / "models/gta3.img";
        if (!fs::is_regular_file(path))
            return; // The core can be installed before the development roster.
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

        // Only a legacy, incomplete base pack needs replacing. Use the normal consent,
        // backup and rollback path for the embedded and external directories together.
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
} // namespace vcs::install
