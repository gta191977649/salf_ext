#include "Platform/SA/Host.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/TxdStore.h"
#include "Platform/SALF/Offsets.h"
namespace stories::host
{
    bool pendingWorldRestart = false;
    bool lcsSelected = false;
    static BYTE* TitleManager()
    {
        using namespace salf::offset;
        const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleA("SALF.asi"));
        if (!base || !DirectsTo(base + GetTitleManagerCall, base + GetTitleManager) ||
            !DirectsTo(base + RequestNewGameCall, base + RequestNewGame) ||
            !Matches(base + ReadWorldReload, "\x8a\x9e\xa6\0\0\0"))
            return nullptr;
        return reinterpret_cast<BYTE*(__cdecl*)()>(base + GetTitleManager)();
    }

    bool RequestVcsWorld()
    {
        using namespace salf::offset;
        const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleA("SALF.asi"));
        auto manager = TitleManager();
        if (!manager || !reinterpret_cast<bool(__thiscall*)(void*, int)>(base + RequestNewGame)(manager, 0))
            return false;
        LogLine("PACK SALF new game reload=%u", manager[ReloadWorld]);
        // SALF treats SA to SA as a script-only restart. VCS has its own IPL and models.
        manager[ReloadWorld] = 1;
        CTxdStore::BeforeWorldChange();
        pendingWorldRestart = true;
        return true;
    }

    // SA's native Mission Pack selector and file loader. This is a dedicated
    // process; a different game must never inherit a partially loaded VCS world.
    BYTE& packId = *reinterpret_cast<BYTE*>(0xb72910);
    using FileOpen = void*(__cdecl*)(const char*, const char*);
    using DataLoad = void(__cdecl*)(const char*);
    DataLoad engineDefault, engineWorld;
    FileOpen engineWater, engineSCM, engineIndex, engineStock;
    DataLoad engineObjects;
    // US 1.0 CText::LoadMissionPackText reads the file synchronously but returns
    // without closing it on both exit paths. Only own opens within our MPACK4 call.
    static void** packTextOwner = nullptr;
    static FileOpen engineOpenText;
    static void* __cdecl OpenPackText(const char* path, const char* mode)
    {
        if (lcsSelected && packId == lcsPack && !lstrcmpiA(path, "MPACK//MPACK5//TEXT.GXT"))
        {
            auto file = engineOpenText(TEST_ROOT "\\update\\gtalcs\\.install\\host\\text.gxt", mode);
            if (packTextOwner)
                *packTextOwner = file;
            return file;
        }
        void* file = engineOpenText(path, mode);
        if (packTextOwner && !lstrcmpiA(path, "MPACK//MPACK4//TEXT.GXT"))
            *packTextOwner = file;
        return file;
    }
    static void __fastcall LoadPackText(void* text)
    {
        void* file = nullptr;
        auto previous = packTextOwner;
        packTextOwner = (selected && packId == vcsPack) || (lcsSelected && packId == lcsPack) ? &file : nullptr;
        reinterpret_cast<void(__thiscall*)(void*)>(sa::addr::LoadPackText)(text);
        packTextOwner = previous;
        if (file)
        {
            const int result = reinterpret_cast<int(__cdecl*)(void*)>(sa::addr::FileMgrClose)(file);
            LogLine("PACK text closed=%d", result == 0);
        }
    }
    using OpenAnimation = void*(__cdecl*)(int, int, const char*);
    OpenAnimation engineAnimation;
    void* __cdecl OnOpenAnimation(int kind, int access, const char* path)
    {
        if (selected)
        {
            path = "UPDATE\\GTAVCS\\ANIM\\PED.IFP";
            LogLine("PACK anim %s", path);
        }
        return engineAnimation(kind, access, path);
    }
    void __cdecl LoadObjects(const char* path)
    {
        if (selected)
        {
            path = "UPDATE\\GTAVCS\\DATA\\OBJECT.DAT";
            LogLine("PACK physics %s", path);
        }
        engineObjects(path);
    }
    void* __cdecl StreamIndex(const char* path, const char* mode)
    {
        if (!selected && !lcsSelected)
            return engineIndex(path, mode);
        const char* dir = nullptr;
        if (!lstrcmpiA(path, "MODELS\\GTA3.IMG"))
            dir = lcsSelected ? TEST_ROOT "\\update\\gtalcs\\.install\\host\\gta3.dir" :
                                TEST_ROOT "\\update\\gtavcs\\.install\\host\\gta3.dir";
        if (!lstrcmpiA(path, "MODELS\\GTA_INT.IMG"))
            dir = lcsSelected ? TEST_ROOT "\\update\\gtalcs\\.install\\host\\gta_int.dir" :
                                TEST_ROOT "\\update\\gtavcs\\.install\\host\\gta_int.dir";
        auto f = engineIndex(dir ? dir : path, mode);
        LogLine("PACK stream %s -> %s ok=%d", path, dir ? dir : path, f != nullptr);
        if (dir && !f)
            Stop("missing host archive index");
        return f;
    }
    bool scrOpened = false, worldOpened = false, booted = false;
    void LeaveVcsWorld()
    {
        if (!booted)
            return;
        // SALF can bypass the default.dat call on title changes. Release the old
        // session while its world still exists, preserving SALF's chosen target.
        if (auto manager = TitleManager())
        {
            LogLine("PACK leave VCS targetPack=%u reload=%u", packId, manager[salf::offset::ReloadWorld]);
            manager[salf::offset::ReloadWorld] = 1;
        }
        VcsSessionEnd();
        CTxdStore::BeforeWorldChange();
        booted = selected = lcsSelected = worldOpened = scrOpened = pendingWorldRestart = false;
        activeMods.clear();
        LogLine("PACK VCS unmounted");
    }
    void __cdecl LoadDefaults(const char* path)
    {
        LeaveVcsWorld();
        if (lcsSelected && packId == lcsPack)
        {
            VerifyStreamQueue();
            LogLine("PACK defaults LCS id=%u", packId);
            return engineDefault("UPDATE\\GTALCS\\DATA\\DEFAULT.DAT");
        }
        if (!selected)
            return engineDefault(path);
        LogLine("PACK defaults id=%u request=%s", packId, path);
        if (packId != vcsPack)
            Stop("pack was deselected before default.dat");
        VerifyStreamQueue();
        engineDefault("UPDATE\\GTAVCS\\DATA\\DEFAULT.DAT");
    }
    void __cdecl LoadWorld(const char* path)
    {
        if (lcsSelected && packId == lcsPack)
        {
            LogLine("PACK world LCS id=%u", packId);
            engineWorld("UPDATE\\GTALCS\\DATA\\GTA_LCS.DAT");
            worldOpened = true;
            return;
        }
        if (!selected)
            return engineWorld(path);
        LogLine("PACK world id=%u request=%s mounted=UPDATE\\GTAVCS\\DATA\\GTA_VCS.DAT", packId, path);
        if (packId != vcsPack)
            Stop("pack was deselected before world");
        bool images = std::any_of(activeMods.begin(), activeMods.end(), [](const auto& entry)
        {
            const auto& key = entry.first;
            return key.ends_with(".dff") || (key.ends_with(".txd") && key != "vcsicons.txd");
        });
        auto dat = images ? "UPDATE\\GTAVCS\\.MODS\\GTA_VCS.DAT" : "UPDATE\\GTAVCS\\DATA\\GTA_VCS.DAT";
        if (!images && GetFileAttributesA(TEST_ROOT "\\update\\gtavcs\\data\\story.dat") != INVALID_FILE_ATTRIBUTES)
            dat = "UPDATE\\GTAVCS\\DATA\\STORY.DAT";
        LogLine("PACK mounted %s mods=%u", dat, unsigned(activeMods.size()));
        engineWorld(dat);
        worldOpened = true;
    }
    void* __cdecl Water(const char* path, const char* mode)
    {
        if (!selected && !lcsSelected)
            return engineWater(path, mode);
        const char* local = lcsSelected ? TEST_ROOT "\\update\\gtalcs\\data\\water.dat" :
                                          TEST_ROOT "\\update\\gtavcs\\data\\water.dat";
        auto f = engineWater(local, mode);
        LogLine("PACK water %s opened=%d", local, f != nullptr);
        if (!f)
            Stop("no water.dat");
        return f;
    }
    void* __cdecl OpenSCM(const char* path, const char* mode)
    {
        if (lcsSelected)
        {
            if (packId != lcsPack || lstrcmpiA(path, "MPACK//MPACK5//SCR.SCM"))
                Stop("unexpected LCS pack path");
            auto file = engineSCM(TEST_ROOT "\\update\\gtalcs\\.install\\host\\scr.scm", mode);
            if (!file)
                Stop("no LCS bootstrap");
            scrOpened = true;
            LogLine("PACK LCS bootstrap opened");
            return file;
        }
        if (!selected)
            return engineSCM(path, mode);
        char cwd[MAX_PATH]{};
        if (!GetCurrentDirectoryA(MAX_PATH, cwd) || lstrcmpiA(cwd, CFileMgr::Profile) ||
            lstrcmpiA(path, "MPACK//MPACK4//SCR.SCM") || packId != vcsPack)
            Stop("unexpected mission pack path");
        auto f = engineSCM(path, mode);
        LogLine("PACK native script id=%u cwd=%s name=%s opened=%d", packId, cwd, path, f != nullptr);
        if (!f)
            Stop("no SCR.SCM");
        scrOpened = true;
        return f;
    }
    void* __cdecl DenyStock(const char* path, const char* mode)
    {
        if (!selected && !lcsSelected)
            return engineStock(path, mode);
        Stop("stock main.scm refused for VCS");
    }
    void __cdecl Station()
    {
        if (selected)
            VcsStation();
        else
            reinterpret_cast<void(__thiscall*)(void*)>(0x4e9e50)(reinterpret_cast<void*>(0x8cb6f8));
    }
    void MountPack()
    {
        using namespace sa::addr;
        if (DirectsTo(LoadPackTextCall, sa::addr::LoadPackText) &&
            Matches(PackTextEpilogue, "\xc6\x47\x23\x01\x5f\x5e\x5d\x5b\x8b\xe5\x5d\xc3"))
        {
            engineOpenText = reinterpret_cast<FileOpen>(OriginalCall(OpenPackTextCall, FileMgrOpen));
            Branch(OpenPackTextCall, uintptr_t(&OpenPackText), 0xe8);
            Branch(LoadPackTextCall, uintptr_t(&LoadPackText), 0xe8);
        }
        else
            LogLine("PACK text using external handler");
        // The title selector must also be available on a standalone LCS installation.
        if (!RegularDirectory(TEST_ROOT "\\update\\gtavcs") && !RegularDirectory(TEST_ROOT "\\update\\gtalcs"))
            Stop("missing Stories root");
        for (auto site : {0x53bc95u, 0x53bc9bu, 0x468e66u, 0x468ec9u, 0x6eaf4du, 0x468e24u, 0x468e79u})
            LogLine("PACK site=%x op=%02x arg=%08x", site, *reinterpret_cast<BYTE*>(site),
                    *reinterpret_cast<unsigned*>(site + 1));
        if (!Matches(0x507030, "\xb9\xf8\xb6\x8c\x00\xe9") ||
            0x50703a + *reinterpret_cast<int*>(0x507036) != 0x4e9e50)
            Stop("radio HUD version");
        Branch(0x507035, uintptr_t(&Station), 0xe9);
        engineDefault = reinterpret_cast<DataLoad>(OriginalCall(0x53bc95, 0x5b9030));
        engineWorld = reinterpret_cast<DataLoad>(OriginalCall(0x53bc9b, 0x5b9030));
        engineSCM = reinterpret_cast<FileOpen>(OriginalCall(0x468e66, 0x538900));
        engineIndex = reinterpret_cast<FileOpen>(OriginalCall(0x5b6183, 0x538900));
        Branch(0x5b6183, uintptr_t(&StreamIndex), 0xe8);
        engineWater = reinterpret_cast<FileOpen>(OriginalCall(0x6eaf4d, 0x538900));
        engineStock = reinterpret_cast<FileOpen>(OriginalCall(0x468ec9, 0x538900));
        engineObjects = reinterpret_cast<DataLoad>(OriginalCall(0x5b925f, 0x5b5360));
        engineAnimation = reinterpret_cast<OpenAnimation>(OriginalCall(0x4d565a, 0x7ecef0));
        Branch(0x4d565a, uintptr_t(&OnOpenAnimation), 0xe8);
        Branch(0x5b925f, uintptr_t(&LoadObjects), 0xe8);
        Branch(0x53bc95, uintptr_t(&LoadDefaults), 0xe8);
        Branch(0x53bc9b, uintptr_t(&LoadWorld), 0xe8);
        Branch(0x468e66, uintptr_t(&OpenSCM), 0xe8);
        Branch(0x468ec9, uintptr_t(&DenyStock), 0xe8);
        Branch(0x6eaf4d, uintptr_t(&Water), 0xe8);
    }

} // namespace stories::host
