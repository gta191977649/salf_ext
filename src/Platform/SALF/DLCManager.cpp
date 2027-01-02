#include "Core/GameResources.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/TxdStore.h"
#include "Platform/SA/VehicleFeatures.h"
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
            !Matches(base + ReadWorldReload, "\x8a\x9e"))
            return nullptr;
        std::uint32_t displacement;
        std::memcpy(&displacement, reinterpret_cast<const void*>(base + ReadWorldReload + 2), sizeof(displacement));
        if (displacement != ReloadWorld)
            return nullptr;
        return reinterpret_cast<BYTE*(__cdecl*)()>(base + GetTitleManager)();
    }

    bool RequestStoryWorld()
    {
        using namespace salf::offset;
        const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleA("SALF.asi"));
        auto manager = TitleManager();
        if (!SupportsExtendedModels() || !manager ||
            !reinterpret_cast<bool(__thiscall*)(void*, int)>(base + RequestNewGame)(manager, 0))
            return false;
        LogLine("PACK SALF new game reload=%u", manager[ReloadWorld]);
        manager[ReloadWorld] = 1;
        EndStorySession(eSessionEnd::Switch);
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
    static void* (__cdecl* engineObjectModel)(const char*, int*);
    static unsigned mappedProfiles;

    static void* __cdecl FindObjectModel(const char* name, int* index)
    {
        // CObjectData reads the legacy export names before IPL placement.
        // Resolve them through the same binding as the streamed DFF. Without
        // a physics profile SA creates a building instead of a moving door.
        if (selected && name)
        {
            const std::string key = std::string(name) + ".dff";
            auto member = CGameResources::Active().m_Bindings.Member(key);
            if (member != key && member.ends_with(".dff"))
            {
                member.resize(member.size() - 4);
                if (auto model = engineObjectModel(member.c_str(), index))
                {
                    ++mappedProfiles;
                    return model;
                }
            }
        }
        return engineObjectModel(name, index);
    }
    // US 1.0 CText::LoadMissionPackText reads the file synchronously but returns
    // without closing it on both exit paths. Only own opens within our MPACK4 call.
    static void** packTextOwner = nullptr;
    static FileOpen engineOpenText;
    static void* __cdecl OpenPackText(const char* path, const char* mode)
    {
        if (lcsSelected && packId == lcsPack && !lstrcmpiA(path, "MPACK//MPACK5//TEXT.GXT"))
        {
            auto file = engineOpenText(AbsoluteResource("BOOT_TEXT"), mode);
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
            path = EngineResource("PED_IFP");
            LogLine("PACK anim %s", path);
        }
        return engineAnimation(kind, access, path);
    }
    static unsigned BindScriptObjectProfiles()
    {
        // SA 1.0 US CBaseModelInfo::m_nObjectInfoIndex and CObjectData.
        // Older exports contain a second, simplified object.dat row for
        // script models. Its explosion bit can disagree with the same PS2
        // object's canonical profile. Bind the original profile before IPL
        // placement without modifying a shared native row or a modded mesh.
        constexpr uintptr_t profiles = 0xBB4A90;
        constexpr unsigned count = 160, stride = 0x50, indexOffset = 0x10;
        const auto& bindings = CGameResources::Active().m_Bindings;
        std::ifstream objects(ResourcePath("OBJECTS"));
        unsigned rebound = 0;
        for (std::string line; std::getline(objects, line);)
        {
            std::istringstream row(line);
            std::string name;
            int slot, source;
            if (!(row >> name >> slot >> source) || source <= 0)
                continue;
            const auto original = bindings.m_Models.find(source);
            if (original == bindings.m_Models.end() || original->second == slot)
                continue;
            const auto alias = ModelInfo(slot);
            const auto canonical = ModelInfo(original->second);
            if (!alias || !canonical)
                continue;
            auto& index = *reinterpret_cast<uint16_t*>(alias + indexOffset);
            const auto target = *reinterpret_cast<const uint16_t*>(canonical + indexOffset);
            if (index >= count || target >= count || index == target)
                continue;
            const auto from = reinterpret_cast<const u8*>(profiles + index * stride);
            const auto to = reinterpret_cast<const u8*>(profiles + target * stride);
            // Match the physical signature of a legacy smashable. Leave
            // independent responses and intentional explosives alone.
            if (from[28] != 20 || to[28] != 20 || !from[31] || to[31] ||
                std::memcmp(from, to, 6 * sizeof(float)) || from[29] != to[29] || from[30] != to[30])
                continue;
            LogLine("PACK object source=%d slot=%d profile=%u canonical=%u", source, slot, index, target);
            index = target;
            ++rebound;
        }
        return rebound;
    }

    void __cdecl LoadObjects(const char* path)
    {
        if (selected || (lcsSelected && CGameResources::Active().m_Manifest.Find("OBJECT")))
        {
            path = EngineResource("OBJECT");
            LogLine("PACK physics %s", path);
        }
        mappedProfiles = 0;
        engineObjects(path);
        if (selected)
            LogLine("PACK physics mapped=%u rebound=%u", mappedProfiles, BindScriptObjectProfiles());
    }
    void* __cdecl StreamIndex(const char* path, const char* mode)
    {
        if (!selected && !lcsSelected)
            return engineIndex(path, mode);
        const char* dir = nullptr;
        if (!lstrcmpiA(path, "MODELS\\GTA3.IMG"))
            dir = AbsoluteResource("HOST_GTA3_INDEX");
        if (!lstrcmpiA(path, "MODELS\\GTA_INT.IMG"))
            dir = AbsoluteResource("HOST_INTERIOR_INDEX");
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
        EndStorySession(eSessionEnd::Switch);
        LogLine("PACK VCS unmounted");
    }
    void EndStorySession(eSessionEnd reason)
    {
        const auto start = GetTickCount();
        const int outgoing = lcsSelected ? lcsPack : selected ? vcsPack : 0;
        const bool switching = reason == eSessionEnd::Switch;
        // On entry from a native game there is no Stories world to tear down.
        if (switching && !booted)
            CTxdStore::DiscardQueuedShadows();
        else
            VcsSessionEnd(reason == eSessionEnd::Restart);
        booted = false;
        // A script restart retains the live IPLs and their bindings until Start
        // exchanges the manifest. Full teardown needs the old bindings through ~CWorld.
        if (reason == eSessionEnd::Restart)
            return;
        selected = lcsSelected = worldOpened = scrOpened = pendingWorldRestart = false;
        activeMods.clear();
        sa::CVehicleFeatures::Bind(nullptr);
        CGameResources::Activate(nullptr);
        if (outgoing)
            LogLine("PACK released id=%d ms=%lu", outgoing, GetTickCount() - start);
        // Snapshot only after releasing our references, and only if a new pool will follow.
        if (switching)
            CTxdStore::BeforeWorldChange();
    }
    void __cdecl LoadDefaults(const char* path)
    {
        LeaveVcsWorld();
        if (!selected && !lcsSelected)
            return engineDefault(path);
        if (packId != (lcsSelected ? lcsPack : vcsPack))
            Stop("pack was deselected before default.dat");
        VerifyStreamQueue();
        LogLine("PACK defaults id=%u mounted=%s", packId, EngineResource("DEFAULT"));
        engineDefault(EngineResource("DEFAULT"));
    }
    void __cdecl LoadWorld(const char* path)
    {
        if (!selected && !lcsSelected)
            return engineWorld(path);
        if (packId != (lcsSelected ? lcsPack : vcsPack))
            Stop("pack was deselected before world");
        const auto dat = EngineResource("WORLD");
        LogLine("PACK world id=%u request=%s mounted=%s mods=%u", packId, path, dat, unsigned(activeMods.size()));
        engineWorld(dat);
        worldOpened = true;
    }
    void* __cdecl Water(const char* path, const char* mode)
    {
        if (!selected && !lcsSelected)
            return engineWater(path, mode);
        const char* local = AbsoluteResource("WATER");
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
            auto file = engineSCM(AbsoluteResource("BOOT_SCM"), mode);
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
        if (selected || lcsSelected)
            VcsStation();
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
        engineObjectModel = reinterpret_cast<decltype(engineObjectModel)>(OriginalCall(0x5B5571, 0x4C5940));
        Branch(0x5B5571, uintptr_t(&FindObjectModel), 0xE8);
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
