#include "Installer/RuntimeFiles.h"
#include "Installer/Installer.h"
#include <cctype>

namespace stories::install
{
    static std::string LowerPath(std::string path)
    {
        for (auto& c : path)
            c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
        return path;
    }

    static unsigned CheckArchive(const fs::path& path, bool external)
    {
        const auto length = fs::file_size(path);
        std::ifstream in(path, std::ios::binary);
        const auto name = path.filename().string();
        auto read = [&](Size at, u32 bytes)
        {
            Bytes result(bytes);
            Require(at <= length && bytes <= length - at &&
                        in.seekg(at).read(reinterpret_cast<char*>(result.data()), bytes),
                    "Cannot read " + name);
            return result;
        };
        const auto header = read(0, 8);
        const auto count = Word(header, 4);
        Require(NameAt(header, 0, 4) == "VER2" && count && count <= 65535 && length % 2048 == 0,
                "Bad IMG header " + name);
        const auto directory = read(8, count * 32);
        if (external)
            Require(SmallFile(fs::path(path).replace_extension(".dir")) == directory,
                    "GTA3.DIR differs from GTA3.IMG");
        std::set<std::string> names;
        std::vector<std::pair<Size, Size>> spans;
        for (u32 row = 0; row < directory.size(); row += 32)
        {
            const auto key = LowerPath(NameAt(directory, row + 8, 24));
            const Size offset = Size(Word(directory, row)) * 2048;
            const auto sectors = Word(directory, row + 4);
            Require(!key.empty() && key.find_first_of("/:") == std::string::npos && names.insert(key).second &&
                        sectors > 0 && sectors <= 65535 && offset >= 8 + directory.size() &&
                        offset + sectors * 2048 <= length,
                    "Bad IMG entry " + name + "/" + key);
            spans.emplace_back(offset, offset + sectors * 2048);
            if (key.ends_with(".dff") || key.ends_with(".txd") || key.ends_with(".ifp"))
            {
                const auto chunk = read(offset, 12);
                const auto type = key.ends_with(".dff") ? 16u : key.ends_with(".txd") ? 22u : 0x33504e41u;
                const auto bytes = Word(chunk, 4);
                Require(Word(chunk, 0) == type && bytes &&
                            bytes <= sectors * 2048 - (type == 0x33504e41u ? 8 : 12),
                        "Bad IMG member " + name + "/" + key);
            }
        }
        std::sort(spans.begin(), spans.end());
        for (size_t i = 1; i < spans.size(); ++i)
            Require(spans[i - 1].second <= spans[i].first, "Overlapping IMG members " + name);
        return count;
    }

    static unsigned CheckList(const fs::path& root, const char* file, bool overlay, std::set<std::string>& checked)
    {
        const auto bytes = SmallFile(root / file);
        std::istringstream input(std::string(bytes.begin(), bytes.end()));
        std::set<std::string> local;
        unsigned entries = 0;
        for (std::string line; std::getline(input, line);)
        {
            std::istringstream row(line);
            std::string kind, path;
            if (!(row >> kind >> path) || kind.starts_with('#'))
                continue;
            kind = LowerPath(kind);
            if (kind == "colfile")
                Require(bool(row >> path), "Bad COLFILE record");
            if (kind != "img" && kind != "ide" && kind != "ipl" && kind != "colfile")
                continue;
            path = LowerPath(path);
            constexpr std::string_view prefix = "update/gtavcs/";
            if (!path.starts_with(prefix))
                continue; // Host files remain owned by SALF and SA.
            path.erase(0, prefix.size());
            Require(!path.empty() && !fs::path(path).has_root_path() && path.find("..") == std::string::npos &&
                        path.find(':') == std::string::npos && (overlay || !path.starts_with(".mods/")),
                    "Invalid DLC reference " + path);
            Require(fs::is_regular_file(root / path) && fs::file_size(root / path),
                    "Missing DLC reference " + path);
            if (kind == "img" && checked.insert(path).second)
                entries += CheckArchive(root / path, path == "models/gta3.img");
            local.insert(path);
        }
        if (std::string_view(file) == "data/default.dat")
        {
            for (const auto* path : {"data/default.ide", "data/vehicles.ide", "data/peds.ide"})
                Require(local.contains(path), std::string("Missing IDE reference ") + path);
        }
        else
        {
            for (std::string name : {"gta3.img", "city.img", "baxter.img", "radar.img", "story.img"})
            {
                if (name == "story.img" && std::string_view(file) == "data/gta_vcs.dat")
                    continue;
                Require(local.contains("models/" + name) || (overlay && local.contains(".mods/" + name)),
                        "Missing IMG reference " + name);
            }
            Require(local.contains("data/maps/city.ide") && local.contains("data/maps/city.ipl"),
                    "Missing city references");
        }
        return entries;
    }

    unsigned ValidateRuntimeFiles(const fs::path& root)
    {
        std::string missing;
        for (auto file : {"data/default.dat",
                          "data/gta_vcs.dat",
                          "data/story.dat",
                          "data/maps/index.json",
                          "data/object.dat",
                          "data/models.tsv",
                          "data/objects.tsv",
                          "data/water.dat",
                          "data/cutscenes.tsv",
                          "anim/ped.ifp",
                          "data/vehicles.ide",
                          "data/default.ide",
                          "data/peds.ide",
                          "data/vcposes.tsv",
                          "data/maps/shells.tsv",
                          "data/maps/rooms.tsv",
                          "data/maps/enex.tsv",
                          ".install/host/gta3.dir",
                          ".install/host/gta_int.dir",
                          "models/gta3.img",
                          "models/gta3.dir",
                          "models/city.img",
                          "models/baxter.img",
                          "models/story.img",
                          ".install/retarget/jera1/actors.bin",
                          "audio/JERA1.wav",
                          "data/opcodes.txt"})
            if (!fs::is_regular_file(root / file) || !fs::file_size(root / file))
                missing += " " + std::string(file);
        Require(missing.empty(), "Missing converted files:" + missing);
        const auto ped = SmallFile(root / "anim/ped.ifp");
        Require(NameAt(ped, 0, 4) == "ANP3" && Word(ped, 4) == ped.size() - 8 && Word(ped, 32) > 0,
                "Bad anim/ped.ifp");
        std::set<std::string> checked;
        unsigned count = 0;
        for (auto list : {"data/default.dat", "data/gta_vcs.dat", "data/story.dat"})
            count += CheckList(root, list, false, checked);
        return count;
    }

    void ValidateOverlay(const fs::path& root)
    {
        std::set<std::string> checked;
        CheckList(root, ".mods/gta_vcs.dat", true, checked);
    }
} // namespace stories::install
