#include "Installer/Overrides.h"
#include "Installer/RuntimeFiles.h"
#include "Installer/SpeechBank.h"
namespace stories::install
{
    std::string Lower(std::string text)
    {
        for (char& c : text)
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
        return text;
    }

    Folders GetOverrides()
    {
        Folders list;
        auto module = GetModuleHandleA("vcs.modloader.dll");
        if (!module)
            return list;
        auto enumerate = reinterpret_cast<Enumerate>(GetProcAddress(module, "VcsOverrides"));
        if (enumerate)
            enumerate([](void* dst, const char* name, unsigned priority)
                      { static_cast<Folders*>(dst)->emplace(name, priority); }, &list);
        return list;
    }

    std::string tOverrideEntry::GetKey() const
    {
        return Lower(std::string(name, strnlen(name, sizeof name)));
    }

    bool IsMemberPath(const fs::path& game, const std::string& relative)
    {
        fs::path p(relative);
        if (p.has_root_path())
            return false;
        auto it = p.begin();
        if (it == p.end() || Lower(it->string()) != "modloader" || ++it == p.end() ||
            it->string().starts_with("."))
            return false;
        if (++it == p.end() || Lower(it->string()) != "gtavcs")
            return false;
        auto cursor = game;
        for (const auto& part : p)
        {
            if (part == ".." || part == "." || part.string().find(':') != std::string::npos)
                return false;
            cursor /= part;
            if (GetFileAttributesW(cursor.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)
                return false;
        }
        return true;
    }

    static bool IsFrontendSample(const std::string& key)
    {
        return key.ends_with(".wav") && std::any_of(std::begin(frontendSamples), std::end(frontendSamples),
            [&](const auto& s) { return key == std::string(s.name) + ".wav"; });
    }

    Overrides Resolve(const fs::path& game, const Folders& folders)
    {
        Overrides result;
        std::map<std::string, unsigned> ranks;
        for (const auto& [dir, priority] : folders)
        {
            if (!priority || !IsMemberPath(game, dir))
                continue;
            auto root = game / dir;
            if (!fs::is_directory(root))
                continue;
            std::error_code ec;
            for (fs::recursive_directory_iterator i(root, fs::directory_options::skip_permission_denied, ec), end;
                 !ec && i != end; i.increment(ec))
            {
                auto path = i->path();
                if (GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)
                {
                    i.disable_recursion_pending();
                    continue;
                }
                auto key = Lower(path.filename().string());
                if (!i->is_regular_file() ||
                    (!key.ends_with(".dff") && !key.ends_with(".txd") && key != "timecyc.dat" && !IsFrontendSample(key)))
                    continue;
                auto source = path.lexically_relative(game).string();
                if (priority > ranks[key] || (priority == ranks[key] && source < result[key]))
                {
                    ranks[key] = priority;
                    result[key] = source;
                }
            }
        }
        return result;
    }

    bool ChunkValid(const fs::path& path, const std::string& name)
    {
        // Refuse malformed chunks before letting the engine read custom data.
        auto n = fs::file_size(path);
        if (n < 28 || n > 32 * 1024 * 1024)
            return false;
        std::ifstream in(path, std::ios::binary);
        u32 header[3];
        if (!in.read((char*)header, 12) || header[0] != (name.ends_with(".dff") ? 16u : 22u))
            return false;
        Size end = Size(header[1]) + 12;
        if (end > n || end < 28)
            return false;
        bool structure = false;
        for (Size p = 12; p < end;)
        {
            if (p + 12 > end || !in.read((char*)header, 12) || header[1] > end - p - 12)
                return false;
            if (p == 12)
                structure = header[0] == 1 && header[1] >= 4;
            p += 12 + header[1];
            in.seekg(p);
        }
        return structure;
    }

    bool OverlayArchive(const fs::path& base, const std::string& archive, const Overrides& choices,
                        Overrides& used, const std::function<void(const std::string&)>& warn)
    {
        const auto game = base.parent_path().parent_path();
        const auto original = base / "models" / archive;
        std::ifstream src(original, std::ios::binary);
        u32 header[2];
        Require(src.read((char*)header, 8) && header[0] == 0x32524556 && header[1] > 0 && header[1] <= 40000,
                "bad IMG header");
        std::vector<tOverrideEntry> entries(header[1]);
        Require(bool(src.read((char*)entries.data(), entries.size() * 32)), "truncated IMG directory");
        Overrides files;
        auto length = fs::file_size(original);
        for (auto& entry : entries)
        {
            Require(entry.blocks && !entry.compressed && (Size(entry.sector) + entry.blocks) * 2048 <= length,
                    "bad IMG extent");
            auto name = entry.GetKey();
            auto it = choices.find(name);
            if (it == choices.end())
                continue;
            auto& path = it->second;
            try
            {
                if (!IsMemberPath(game, path) || Lower(fs::path(path).filename().string()) != name ||
                    !ChunkValid(game / path, name))
                {
                    warn("Invalid RenderWare resource: " + path);
                    continue;
                }
                if (name == "office17.dff" || name == "office18.dff")
                {
                    warn("Face topology cannot be verified: " + path);
                    continue;
                }
                files.emplace(name, path);
            }
            catch (const std::exception& e)
            {
                warn(path + ": " + e.what());
            }
        }
        if (files.empty())
            return false;
        auto dest = base / ".mods" / archive;
        Directories(base, ".mods");
        Safe(dest);
        std::ofstream out(dest, std::ios::binary | std::ios::trunc);
        Bytes buffer(256 * 1024);
        auto sector = u32((8 + entries.size() * 32 + 2047) / 2048);
        out.seekp(Size(sector) * 2048);
        for (auto& entry : entries)
        {
            std::ifstream overrideFile;
            auto name = entry.GetKey();
            auto* file = &src;
            Size size = Size(entry.blocks) * 2048;
            if (auto it = files.find(name); it != files.end())
            {
                auto path = game / it->second;
                overrideFile.open(path, std::ios::binary);
                size = fs::file_size(path);
                Require(size && size <= 32 * 1024 * 1024, "mod size changed during load");
                file = &overrideFile;
            }
            else
                src.seekg(Size(entry.sector) * 2048);
            entry.sector = sector;
            entry.blocks = uint16_t((size + 2047) / 2048);
            sector += entry.blocks;
            for (Size pos = 0; pos < size;)
            {
                auto n = u32(std::min<Size>(size - pos, buffer.size()));
                Require(file->read((char*)buffer.data(), n) && out.write((char*)buffer.data(), n),
                        "stream image I/O");
                pos += n;
            }
            static const char zeros[2048]{};
            out.write(zeros, (2048 - size % 2048) % 2048);
        }
        out.seekp(0);
        out.write((char*)header, 8);
        out.write((char*)entries.data(), entries.size() * 32);
        out.close();
        Require(out && fs::file_size(dest) == Size(sector) * 2048, "incomplete override archive");
        used.insert(files.begin(), files.end());
        return true;
    }

    Overrides MountOverrides(const fs::path& base, const Overrides& choices,
                             const std::function<void(const std::string&)>& warn)
    {
        Overrides used;
        if (choices.empty())
            return used;
        bool story = fs::is_regular_file(base / "data/story.dat");
        auto dat = SmallFile(base / (story ? "data/story.dat" : "data/gta_vcs.dat"));
        std::string lines(dat.begin(), dat.end());
        for (auto name : {"GTA3.IMG", "CITY.IMG", "BAXTER.IMG", "STORY.IMG"})
        {
            if (!story && !strcmp(name, "STORY.IMG"))
                continue;
            if (!OverlayArchive(base, name, choices, used, warn))
                continue;
            const auto path = std::string("UPDATE\\GTAVCS\\MODELS\\") + name;
            auto pos = lines.find(path);
            Require(pos != std::string::npos, "archive missing in DAT");
            lines.replace(pos, path.size(), std::string("UPDATE\\GTAVCS\\.MODS\\") + name);
        }
        if (!used.empty())
        {
            auto dest = base / ".mods/gta_vcs.dat";
            Safe(dest);
            std::ofstream out(dest, std::ios::binary);
            out << lines;
            out.close();
            Require(bool(out), "unable to write overlay DAT");
            ValidateOverlay(base);
        }
        if (auto icons = choices.find("vcsicons.txd"); icons != choices.end() &&
            ChunkValid(base.parent_path().parent_path() / icons->second, icons->first))
            used.insert(*icons);
        for (auto& [key, path] : choices)
            if (IsFrontendSample(key))
                used.emplace(key, path);
            else if (!used.contains(key))
                warn("Unused replacement: " + path);
        return used;
    }
} // namespace stories::install
