#include "Installer/Overrides.h"
#include "Installer/BuildingConverter.h"
#include "Core/FileMgr.h"
#include "Installer/RuntimeFiles.h"
#include "Installer/PackageLocator.h"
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

    Folders GetOverrides(bool lcs)
    {
        Folders list;
        auto module = GetModuleHandleA("vcs.modloader.dll");
        if (!module)
            return list;
        const auto visit = +[](void* dst, const char* name, unsigned priority)
        { static_cast<Folders*>(dst)->emplace(name, priority); };
        using StoriesEnumerate = void (*)(bool, decltype(+visit), void*);
        if (auto enumerate = reinterpret_cast<StoriesEnumerate>(GetProcAddress(module, "StoriesOverrides")))
            enumerate(lcs, visit, &list);
        else if (!lcs)
            if (auto legacy = reinterpret_cast<Enumerate>(GetProcAddress(module, "VcsOverrides")))
                legacy(visit, &list);
        return list;
    }

    std::string tOverrideEntry::GetKey() const
    {
        return Lower(std::string(name, strnlen(name, sizeof name)));
    }

    bool IsMemberPath(const fs::path& game, const std::string& relative, eStory story)
    {
        fs::path p(relative);
        if (p.has_root_path())
            return false;
        auto it = p.begin();
        if (it == p.end() || Lower(it->string()) != "modloader" || ++it == p.end() ||
            it->string().starts_with("."))
            return false;
        if (++it == p.end() || Lower(it->string()) != (story == eStory::LCS ? "gtalcs" : "gtavcs"))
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
        return key.ends_with(".wav") &&
               std::any_of(std::begin(frontendSamples), std::end(frontendSamples),
                           [&](const auto& s) { return key == std::string(s.name) + ".wav"; });
    }

    static Overrides ResolveFiles(const fs::path& game, const Folders& folders, eStory story,
                                  const CModelBindings* bindings)
    {
        Overrides result;
        std::map<std::string, unsigned> ranks;
        for (const auto& [dir, priority] : folders)
        {
            if (!priority || !IsMemberPath(game, dir, story))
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
                if (bindings)
                    key = bindings->Member(key);
                else if (key != "timecyc.dat")
                    continue;
                const bool radio = key == "radio.dat" || key.ends_with(".vb");
                if (!radio && story == eStory::LCS && key != "timecyc.dat" && key != "handling.cfg" &&
                    !key.ends_with(".dff") && !key.ends_with(".txd"))
                    continue;
                if (!i->is_regular_file() ||
                    (!radio && !key.ends_with(".dff") && !key.ends_with(".txd") && key != "timecyc.dat" &&
                     key != "handling.cfg" && !IsFrontendSample(key)))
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

    Overrides Resolve(const fs::path& game, const Folders& folders, const CGameResources& resources)
    {
        return ResolveFiles(game, folders, resources.m_Manifest.m_Story, &resources.m_Bindings);
    }

    fs::path TimeCyclePath(const fs::path& game, eStory story)
    {
        // Never activate another world, mount its archives or inspect its disc.
        const auto root = CPackageLocator::Find(game, story, true);
        const auto manifest = CResourceManifest::Load(root, story);
        auto files = ResolveFiles(game, GetOverrides(story == eStory::LCS), story, nullptr);
        if (auto it = files.find("timecyc.dat"); it != files.end())
            return game / it->second;
        return manifest.Get("TIMECYCLE").absolute;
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

    bool OverlayArchive(const CGameResources& resources, const fs::path& original, const fs::path& dest,
                        const Overrides& choices, Overrides& used,
                        const std::function<void(const std::string&)>& warn)
    {
        const auto& base = resources.m_Manifest.m_Root;
        const auto game = base.parent_path().parent_path();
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
                if (!IsMemberPath(game, path, resources.m_Manifest.m_Story) ||
                    resources.m_Bindings.Member(Lower(fs::path(path).filename().string())) != name ||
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
        std::map<std::string, Bytes> converted;
        if (resources.m_Manifest.m_Story == eStory::LCS &&
            std::ranges::any_of(entries, [](const auto& e) { return e.GetKey().starts_with("lcb"); }))
            converted = ConvertLibertyCranes(resources.m_Manifest, src, entries);
        if (files.empty() && converted.empty())
            return false;
        Directories(base, dest.parent_path().lexically_relative(base));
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
            else if (auto it = converted.find(name); it != converted.end())
            {
                Require(bool(out.write(reinterpret_cast<const char*>(it->second.data()), it->second.size())),
                        "Cannot publish LCS crane sector");
                entry.sector = sector;
                sector += entry.blocks;
                continue;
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

    Overrides MountOverrides(CGameResources& resources, const Overrides& choices,
                             const std::function<void(const std::string&)>& warn)
    {
        Overrides used;
        auto& manifest = resources.m_Manifest;
        const auto& base = manifest.m_Root;
        if (auto cfg = choices.find("handling.cfg"); cfg != choices.end())
        {
            const auto game = base.parent_path().parent_path();
            Require(IsMemberPath(game, cfg->second, manifest.m_Story), "Invalid handling override");
            const auto path = game / cfg->second;
            resources.m_Handling = CHandlingDataMgr::Load(path, manifest.m_Story, base);
            used.insert(*cfg);
            manifest.m_Signature += std::to_string(fs::last_write_time(path).time_since_epoch().count());
        }
        for (const auto& [name, file] : choices)
            if (name == "radio.dat" || name.ends_with(".vb"))
            {
                const auto game = base.parent_path().parent_path();
                Require(IsMemberPath(game, file, manifest.m_Story), "Invalid radio override");
                used.emplace(name, file);
                manifest.m_Signature +=
                    file + std::to_string(fs::last_write_time(game / file).time_since_epoch().count());
            }
        auto cache = base / ".mods";
        if (CFileMgr::MultiInstance)
            cache /= fs::path(CFileMgr::Build).filename();
        auto folder = cache / "a";
        if (auto active = CGameResources::Current();
            active && fs::path(active->m_Manifest.Get("WORLD").absolute).parent_path() == folder)
            folder = cache / "b";
        std::map<size_t, fs::path> replacements;
        for (size_t i = 0; i < manifest.m_Archives.size(); ++i)
        {
            const auto& img = manifest.m_Archives[i];
            if (!img.owned || (choices.empty() && manifest.m_Story != eStory::LCS))
                continue;
            auto target = folder / (std::to_string(i) + ".img");
            if (OverlayArchive(resources, img.path.absolute, target, choices, used, warn))
            {
                CheckArchive(target, false);
                replacements.emplace(i, target);
            }
        }
        std::map<size_t, fs::path> pages;
        for (const auto& [offset, data] : ConvertPlacements(manifest, used))
        {
            Directories(base, folder.lexically_relative(base));
            const auto target = folder / ("w" + std::to_string(pages.size()) + ".ipl");
            Safe(target);
            std::ofstream out(target, std::ios::binary);
            out << data;
            out.close();
            Require(bool(out), "Cannot publish Stories placements");
            pages.emplace(offset, target);
        }
        if (!replacements.empty() || !pages.empty())
        {
            Safe(folder / "gta.dat");
            manifest.Overlay(replacements, folder / "gta.dat", pages);
        }
        if (auto icons = choices.find(manifest.m_Story == eStory::VCS ? "vcsicons.txd" : "lcsicons.txd");
            icons != choices.end() && ChunkValid(base.parent_path().parent_path() / icons->second, icons->first))
            used.insert(*icons);
        for (auto& [key, path] : choices)
            if (IsFrontendSample(key))
                used.emplace(key, path);
            else if (!used.contains(key))
                warn("Unused replacement: " + path);
        return used;
    }
} // namespace stories::install
