// Optional Mod Loader 0.3.x adapter. The loader owns profiles and conflict priority.
#include <modloader/modloader.h>
#include <windows.h>
#include <algorithm>
#include <map>
#include <filesystem>
#include <mutex>
#include <string>

namespace
{
    std::mutex guard;
    std::map<std::string, unsigned> mounted;
    std::string Lower(std::string s)
    {
        for (char& c : s)
        {
            if (c == '/')
                c = '\\';
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
        }
        return s;
    }
    int classify(modloader_plugin_t*, modloader_file_t* f)
    {
        if (!f || !f->parent || !f->buffer || !(f->flags & MODLOADER_FF_IS_DIRECTORY))
            return MODLOADER_BEHAVIOUR_NO;
        if (f->pos_filedir >= f->pos_eos)
            return MODLOADER_BEHAVIOUR_NO;
        auto relative = Lower(f->buffer + f->pos_filedir);
        const bool lcs = relative == "gtalcs" || relative == "gtalcs\\";
        if (!lcs && relative != "gtavcs" && relative != "gtavcs\\")
            return MODLOADER_BEHAVIOUR_NO;
        // Like SALF, take ownership of a title folder as a unit. Distinct mod
        // directories must coexist even if both contain a file of the same name.
        f->behaviour = (lcs ? 0x4c43533500000000ULL : 0x5643533400000000ULL) | f->parent->id;
        return MODLOADER_BEHAVIOUR_YES;
    }
    int add(modloader_plugin_t* api, const modloader_file_t* f)
    {
        std::lock_guard lock(guard);
        mounted[f->buffer] = f->parent->priority;
        if (api->loader && api->loader->Log)
            api->loader->Log("Stories folder %s priority=%u", f->buffer, f->parent->priority);
        return 0;
    }
    int drop(modloader_plugin_t*, const modloader_file_t* f)
    {
        std::lock_guard lock(guard);
        mounted.erase(f->buffer);
        return 0;
    }
} // namespace
extern "C" __declspec(dllexport) void GetLoaderVersion(uint8_t* a, uint8_t* b, uint8_t* c)
{
    *a = MODLOADER_VERSION_MAJOR;
    *b = MODLOADER_VERSION_MINOR;
    *c = MODLOADER_VERSION_REVISION;
}
extern "C" __declspec(dllexport) void GetPluginData(modloader_plugin_t* p)
{
    static const char* extensions[] = {"dff", "txd"};
    p->extable = extensions;
    p->extable_len = 2;
    p->priority = 1; // Handler search in Mod Loader 0.3.7 visits lower numbers first.
    p->GetAuthor = [](modloader_plugin_t*) { return "San Andreas Stories Runtime"; };
    p->GetVersion = [](modloader_plugin_t*) { return "1.0"; };
    p->GetBehaviour = classify;
    p->OnStartup = [](modloader_plugin_t*) { return 0; };
    p->OnShutdown = [](modloader_plugin_t*)
    {
        std::lock_guard lock(guard);
        mounted.clear();
        return 0;
    };
    p->InstallFile = add;
    p->ReinstallFile = add;
    p->UninstallFile = drop;
    p->Update = [](modloader_plugin_t*) {};
}
extern "C" __declspec(dllexport) void StoriesOverrides(bool lcs, void (*visit)(void*, const char*, unsigned),
                                                       void* dst)
{
    std::lock_guard lock(guard);
    for (const auto& [dir, priority] : mounted)
    {
        auto path = Lower(dir);
        if (path.ends_with('\\'))
            path.pop_back();
        if (path.ends_with(lcs ? "\\gtalcs" : "\\gtavcs"))
            visit(dst, dir.c_str(), priority);
    }
}
extern "C" __declspec(dllexport) void VcsOverrides(void (*visit)(void*, const char*, unsigned), void* dst)
{
    StoriesOverrides(false, visit, dst);
}
