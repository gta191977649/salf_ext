#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Platform/SALF/Offsets.h"
#include "Platform/SA/CrashReport.h"
#include "Platform/SA/Radio.h"
#include "Platform/SA/PlayerRules.h"
#include "Core/GameResources.h"
#include "Core/Game.h"
#include "Platform/SA/AnimInterpolator.h"
#include "Platform/SA/GameAudio.h"
#include "Platform/SA/Transit.h"
#include "Platform/SA/TxdStore.h"
#include "Platform/SA/WaterRender.h"
#include "Platform/SA/PedRender.h"
#include "Platform/SA/VehicleRender.h"
#include "Platform/SA/VehicleFeatures.h"
#include "Platform/SA/BuildingRender.h"
#include "Renderer/Radar.h"
#include "Frontend/Frontend.h"
#include "Frontend/LoadingScreen.h"
#include "Debug/Probe.h"
#include "Debug/DebugLog.h"
#include "SaveGame/GenericGameStorage.h"
#include <cstdarg>
namespace stories::host
{
    static const char* exe = TEST_ROOT "\\SASR.exe";
    static const char* windowClass = "SASR Lab";
    static const wchar_t* privateCaption = nullptr;
    static const char* instanceName = nullptr;
    static bool hostTest = false;
    static bool playerHost = false;
    static const char* const& profile = CFileMgr::Profile;
    static char gallery[MAX_PATH], tracks[MAX_PATH];
    constexpr uintptr_t gameUser = 0xC92368, gameGallery = 0xC92268, gameTracks = 0xC92168;
    constexpr uintptr_t savePrefix = 0xC16F18;
    HANDLE file = INVALID_HANDLE_VALUE;

    void* ReadStream(Bytes& data, int type, uintptr_t reader)
    {
        using namespace sa::addr;
        struct
        {
            u8* data;
            unsigned size;
        } buffer{data.data(), unsigned(data.size())};
        auto stream = reinterpret_cast<void*(__cdecl*)(int, int, void*)>(StreamOpen)(3, 1, &buffer);
        if (!stream)
            return nullptr;
        void* result = nullptr;
        if (reinterpret_cast<int(__cdecl*)(void*, int, void*, void*)>(StreamFindChunk)(stream, type, nullptr,
                                                                                       nullptr))
            result = reinterpret_cast<void*(__cdecl*)(void*)>(reader)(stream);
        reinterpret_cast<int(__cdecl*)(void*, void*)>(StreamClose)(stream, nullptr);
        return result;
    }

    void* LoadDictionary(const fs::path& path)
    {
        auto data = install::SmallFile(path);
        return ReadStream(data, 22, sa::addr::ReadTxd);
    }

    namespace
    {
        bool storiesReady = false;

        HMODULE Fastman()
        {
            auto module = GetModuleHandleA("$fastman92limitAdjuster.asi");
            return module ? module : GetModuleHandleA("fastman92limitAdjuster.asi");
        }

        unsigned ModelSlots()
        {
            using namespace sa::addr;
            if (!Matches(ModelTableInit, "\x53\x56\x57\x33\xc0\xb9") ||
                !Matches(ModelTableInitOperand - 1, "\xbf") || !Matches(ModelTableInitOperand + 4, "\xf3\xab") ||
                memcmp(reinterpret_cast<void*>(ModelTableInitOperand), reinterpret_cast<void*>(ModelTableOperand),
                       4))
                return 0;
            unsigned count;
            memcpy(&count, reinterpret_cast<void*>(ModelTableInit + 6), 4);
            return count;
        }
    } // namespace

    unsigned FirstPathModel()
    {
        if (!Matches(sa::addr::ScenePathRequest() - 15, "\x8d\xbd"))
            return 0;
        unsigned model;
        memcpy(&model, reinterpret_cast<void*>(sa::addr::ScenePathRequest() - 13), 4);
        return model;
    }

    bool SupportsExtendedModels()
    {
        return storiesReady;
    }

    static void LogHostLayout(const char* stage)
    {
        LogLine("HOST TEST layout stage=%s SALF=%d models=%u paths=%u", stage,
                GetModuleHandleA("SALF.asi") != nullptr, ModelSlots(), FirstPathModel());
    }

    static DWORD WINAPI ShowDependencyWarning(void* context)
    {
        char text[768];
        snprintf(text, sizeof(text),
                 "San Andreas Stories Runtime (SASR) is an SCM runtime that extends San Andreas Legacy Framework "
                 "(SALF) to run Liberty City Stories and Vice City Stories.\n\n"
                 "%s\n\nSupported version: SALF 1.0.0 or 1.1.0\n"
                 "Install SALF 1.0.0 or 1.1.0 and make sure scripts\\SALF.asi loads before scripts\\SASR.asi. "
                 "Then restart the game.",
                 static_cast<const char*>(context));
        MessageBoxA(nullptr, text, "SASR - Stories unavailable", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
        LogLine("HOST dependency warning dismissed");
        return 0;
    }

    static bool RequireSalf(const char* root)
    {
        // The SALF hook offsets are specific to each verified build.
        char expected[MAX_PATH], loaded[MAX_PATH];
        snprintf(expected, sizeof(expected), "%s\\scripts\\SALF.asi", root);
        const auto module = GetModuleHandleA("SALF.asi");
        const char* reason = nullptr;
        if (GetFileAttributesA(expected) == INVALID_FILE_ATTRIBUTES)
            reason = "SALF was not found in the scripts folder.";
        else
        {
            try
            {
                const auto hash = Hash256(install::SmallFile(expected));
                salf::offset::use110 = hash == "6b92c2256a2a62eb5c35c2e1ff327f989d13c1048e7cb53535cb49879fc20e06";
                if (!salf::offset::use110 &&
                    hash != "41fb85518cf8ad4e24974015d9cab1308cb6ab6d1109e098b1e414e408012c9f")
                    reason = "This build of SALF is not supported.";
            }
            catch (const std::exception&)
            {
                reason = "SASR could not read scripts\\SALF.asi.";
            }
        }
        if (!reason)
        {
            const auto n = module ? GetModuleFileNameA(module, loaded, MAX_PATH) : 0;
            if (!n || n >= MAX_PATH || lstrcmpiA(loaded, expected) || !GetProcAddress(module, "SalfApiExport"))
                reason = "SALF was found but its API is unavailable.";
            else if (sa::addr::hoodlum && !salf::offset::use110)
                reason = "The HOODLUM 1.0 US executable requires SALF 1.1.0.";
            else if (Fastman())
                reason = "Disable fastman92 Limit Adjuster. SALF already provides the required engine limits.";
        }
        if (!reason)
            return true;
        LogLine("HOST warning %s", reason);
        // Attach runs under the loader lock. Display the dialog on a worker after returning.
        if (!QueueUserWorkItem(ShowDependencyWarning, const_cast<char*>(reason), WT_EXECUTEDEFAULT))
            LogLine("HOST cannot queue dependency warning error=%lu", GetLastError());
        return false;
    }

    static void CheckHost()
    {
        const auto slots = ModelSlots(), paths = FirstPathModel();
        storiesReady = slots == 32000 && paths == sa::addr::PathModelFirst && !Fastman();
        LogLine("HOST SALF %s models=%u paths=%u ready=%d", salf::offset::use110 ? "1.1.0" : "1.0.0", slots,
                paths, storiesReady);
        if (!storiesReady)
            MessageBoxA(nullptr,
                        "SASR requires the engine limits provided by SALF.\n\n"
                        "Disable other limit adjusters, check your SALF installation and restart the game.",
                        "SASR - Stories unavailable", MB_OK | MB_ICONWARNING | MB_TASKMODAL);
    }

    u8* ModelInfo(int saModel)
    {
        using namespace sa::addr;
        if (saModel < 0 || saModel >= CModelBindings::ReservedStart ||
            (saModel >= CModelBindings::ExtendedStart && !SupportsExtendedModels()) || !ModelSlots())
            return nullptr;
        u8** table;
        std::memcpy(&table, reinterpret_cast<void*>(ModelTableOperand), sizeof(table));
        return table ? table[saModel] : nullptr;
    }

    bool HasCollisionModel(int saModel)
    {
        // US 1.0 CObject::Init dereferences CBaseModelInfo::m_pColModel unconditionally.
        auto info = ModelInfo(saModel);
        return info && *reinterpret_cast<void**>(info + 0x14);
    }

    bool CheckModel(Bytes& dff, Bytes& txd)
    {
        using namespace sa::addr;
        auto current = reinterpret_cast<void*(__cdecl*)()>(CurrentTxd);
        auto select = reinterpret_cast<void*(__cdecl*)(void*)>(SetCurrentTxd);
        void* previous = current();
        auto dictionary = ReadStream(txd, 22, ReadTxd);
        if (!dictionary)
            return false;
        select(dictionary);
        auto clump = ReadStream(dff, 16, ReadClump);
        select(previous);
        if (clump)
            reinterpret_cast<int(__cdecl*)(void*)>(DestroyClump)(clump);
        reinterpret_cast<int(__cdecl*)(void*)>(DestroyTxd)(dictionary);
        return clump && current() == previous;
    }

    void LogLine(const char* format, ...)
    {
        if (file == INVALID_HANDLE_VALUE)
            return;
        char buf[768];
        va_list args;
        va_start(args, format);
        int n = vsnprintf(buf, sizeof(buf) - 2, format, args);
        va_end(args);
        if (n <= 0 || n >= int(sizeof(buf) - 2))
            return;
        // Never take a logging lock or allocate in the exception handler.
        if (strncmp(buf, "FAULT ", 6))
            debug::CDebugLog::Forward({buf, size_t(n)});
        buf[n++] = '\r';
        buf[n++] = '\n';
        DWORD done;
        WriteFile(file, buf, DWORD(n), &done, nullptr);
    }

    // Once inside this dedicated test copy, continuing without redirection is unsafe.
    [[noreturn]] void Stop(const char* why)
    {
        LogLine("HOST FAIL %s", why);
        if (file != INVALID_HANDLE_VALUE)
            FlushFileBuffers(file);
        crash::Stop(why);
    }

    bool RegularDirectory(const char* path)
    {
        DWORD a = GetFileAttributesA(path);
        return a != INVALID_FILE_ATTRIBUTES &&
               (a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY;
    }

    bool PlainFile(HANDLE f)
    {
        BY_HANDLE_FILE_INFORMATION info{};
        return GetFileInformationByHandle(f, &info) && info.nNumberOfLinks == 1 &&
               !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
    }

    // HOODLUM needs the address translation introduced in SALF 1.1.0.
    bool SupportedGame()
    {
        auto* base = reinterpret_cast<const BYTE*>(GetModuleHandleA(nullptr));
        if (uintptr_t(base) != 0x400000)
            return false;
        auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
            nt->FileHeader.TimeDateStamp != 0x427101ca || nt->OptionalHeader.AddressOfEntryPoint != 0x424570)
            return false;
        sa::addr::hoodlum = nt->OptionalHeader.SizeOfImage == 0x1177000;
        if (!sa::addr::hoodlum && nt->OptionalHeader.SizeOfImage != 0x8B1000)
            return false;
        HANDLE f = CreateFileA(exe, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (f == INVALID_HANDLE_VALUE)
            return false;
        const DWORD size = sa::addr::hoodlum ? 14383616 : 5190656;
        if (!PlainFile(f) || GetFileSize(f, nullptr) != size)
        {
            CloseHandle(f);
            return false;
        }
        Bytes data(size);
        DWORD total = 0;
        const bool read = ReadFile(f, data.data(), size, &total, nullptr) && total == size;
        CloseHandle(f);
        if (!read)
            return false;
        try
        {
            const auto hash = Hash256(data);
            if (!sa::addr::hoodlum)
                return hash == "7aa540973455921444362ee9934cf33828c537bb81fc296e7693f41cdb6fde8f";
            // Original US 1.0 HOODLUM and the same image with Large Address Aware enabled.
            return hash == "a559aa772fd136379155efa71f00c47aad34bbfeae6196b0fe1047d0645cbd26" ||
                   hash == "f01a00ce950fa40ca1ed59df0e789848c6edcf6405456274965885d0929343ac";
        }
        catch (const std::exception&)
        {
            return false;
        }
    }

    bool DirectsTo(uintptr_t site, uintptr_t target)
    {
        auto* raw = reinterpret_cast<const BYTE*>(site);
        uint32_t rel;
        memcpy(&rel, raw + 1, 4);
        return *raw == 0xe8 && site + 5 + rel == target;
    }

    static int __cdecl SetClumpAnimation(sa::tAnimInterpolator* interpolator, sa::tAnimClip* clip)
    {
        if (!interpolator || !clip || !clip->scheme)
            return 0;
        if (!sa::InitialiseAnimBlend(*interpolator, *clip))
        {
            if (clip->scheme->type == sa::AnimBlendPlugin)
            {
                static bool warned = false;
                if (!warned)
                {
                    warned = true;
                    LogLine("ANIM_BLEND unexpected layout nodes=%d stride=%d, retaining RW initialiser",
                            interpolator->nodes, clip->scheme->poseStride);
                }
            }
            using SetAnim = int(__cdecl*)(sa::tAnimInterpolator*, sa::tAnimClip*);
            return reinterpret_cast<SetAnim>(sa::addr::RtAnimSetCurrentAnim)(interpolator, clip);
        }
        static bool reported = false;
        if (!reported)
        {
            reported = true;
            LogLine("ANIM_BLEND clump initialised nodes=%d stride=%d", interpolator->nodes,
                    interpolator->poseStride);
        }
        return 1;
    }

    // Only the process's initial, single-threaded ASI loading phase installs these.
    void WriteCode(uintptr_t site, const BYTE* code, size_t length)
    {
        auto* dst = reinterpret_cast<void*>(site);
        DWORD old, ignored;
        if (!VirtualProtect(dst, length, PAGE_EXECUTE_READWRITE, &old))
            Stop("protect");
        memcpy(dst, code, length);
        if (!VirtualProtect(dst, length, old, &ignored) ||
            !FlushInstructionCache(GetCurrentProcess(), dst, length))
            Stop("commit");
    }

    static void WriteInstruction(uintptr_t site, const BYTE (&code)[5])
    {
        WriteCode(site, code, sizeof(code));
    }

    void ReplaceWithCall(uintptr_t site, uintptr_t target, size_t length)
    {
        BYTE code[12];
        Require(length >= 5 && length <= sizeof(code), "Unexpected SA instruction span");
        std::fill_n(code, length, BYTE(0x90));
        code[0] = 0xe8;
        const u32 relative = target - (site + 5);
        memcpy(code + 1, &relative, sizeof(relative));
        WriteCode(site, code, length);
    }

    void Branch(uintptr_t site, uintptr_t target, BYTE op)
    {
        unsigned char code[5]{op};
        uint32_t rel = target - (site + sizeof(code));
        memcpy(code + 1, &rel, 4);
        WriteInstruction(site, code);
    }

    static void MuteTestAudio()
    {
        // Preserve the user's settings. Only this SA process receives zero mixer gain.
        for (uintptr_t site : {sa::addr::SetMusicMasterVolume, sa::addr::SetEffectsMasterVolume})
        {
            if (!Matches(site, "\x0f\xbe\x44\x24\x04"))
                Stop("unsupported test mixer");
            WriteInstruction(site, {0xb8, 0, 0, 0, 0});
        }
        LogLine("TEST private desktop, SA mixer and VCS output muted");
    }

    // VCS interiors use real negative Z coordinates. Skip just the two tail
    // dispatches from CWorld::Process to RemoveFallenPeds/RemoveFallenCars.
    // Do not alter SA's global float constant or the source executable.
    bool selected = false;
    stories::install::Overrides activeMods;
    extern "C" const char* VcsClimatePath()
    {
        auto it = activeMods.find("timecyc.dat");
        return it == activeMods.end() ? stories::AbsoluteResource("TIMECYCLE") : it->second.c_str();
    }
    extern "C" const char* VcsSource(const char* name)
    {
        auto it = activeMods.find(stories::install::Lower(name));
        return it == activeMods.end() ? "original (no active override)" : it->second.c_str();
    }
    void __cdecl FallenPeds()
    {
        if (!selected)
            reinterpret_cast<void(__cdecl*)()>(0x565cb0)();
    }
    void __cdecl FallenCars()
    {
        if (!selected)
            reinterpret_cast<void(__cdecl*)()>(0x565e80)();
    }
    // US 1.0 CCarEnterExit::GetPositionToOpenCarDoor reads the seat distance
    // as an array index when a task has no door yet. Its default door path
    // discards the animation offset and uses a zero vector at the seat.
    // Preserve the native thiscall result buffer and both stack arguments.
    static CVector* __fastcall EntryDoorOffset(void* group, void*, CVector* out, unsigned index)
    {
        if (selected && index > 2) // ENTER_FRONT, ENTER_REAR, ENTER_BIKE_FRONT
        {
            *out = {};
            return out;
        }
        using Compute = CVector*(__thiscall*)(void*, CVector*, unsigned);
        return reinterpret_cast<Compute>(sa::addr::ComputeAnimDoorOffsets)(group, out, index);
    }

    // CWorld::Process caches the next moving node before running control.
    // An earlier update can destroy that entity. Its final CPlaceable vtable
    // contains only a destructor â€” slot 0x28 is unrelated read-only data.
    extern "C" __attribute__((used)) bool __cdecl StoriesExpiredEntity()
    {
        if (!selected && !lcsSelected)
            return false;
        static bool reported = false;
        if (!std::exchange(reported, true))
            LogLine("WORLD skipped destroyed moving entity before ProcessControl");
        return true;
    }

    __attribute__((naked)) static void MovingEntityControl()
    {
        // ESI holds the entity, EDI already points to the following node.
        // Both passes test EDI at site+28. Skip the post-control flag reads
        // as well as the virtual call when the entity has been destroyed.
        __asm__("movl (%esi), %eax\ncmpl $0x863c40, %eax\njne 1f\n"
                "call _StoriesExpiredEntity\ntestb %al, %al\njz 1f\n"
                "addl $23, (%esp)\nret\n"
                "1: movl %esi, %ecx\nmovl (%esi), %eax\njmp *0x28(%eax)\n");
    }

    static void InstallMovingControl()
    {
        constexpr uintptr_t normal = 0x56863B, postponed = 0x5686ED;
        if (!Matches(normal, "\x8b\x06\x8b\xce\xff\x50\x28") ||
            !Matches(postponed, "\x8b\x16\x8b\xce\xff\x52\x28"))
            Stop("unexpected moving entity dispatch");
        for (auto site : {normal, postponed})
        {
            if (!Matches(site + 7, "\x8b\x46\x1c\xa8\x04\x75\x07\xa9\x00\x00\x04\x00\x74\x07\x8b\xce") ||
                !DirectsTo(site + 23, 0x542860) || !Matches(site + 28, "\x85\xff"))
                Stop("unexpected moving entity continuation");
            ReplaceWithCall(site, uintptr_t(&MovingEntityControl), 7);
        }
    }

    void NativeDepth()
    {
        if (!Matches(0x568ab5, "\xe9\xf6\xd1\xff\xff") || !Matches(0x568ac5, "\xe9\xb6\xd3\xff\xff"))
            Stop("unexpected fallen entity dispatch");
        Branch(0x568ab5, uintptr_t(&FallenPeds), 0xe9);
        Branch(0x568ac5, uintptr_t(&FallenCars), 0xe9);

        LogLine("DEPTH native VCS coordinates, fallen peds/cars disabled");
    }
    char* __cdecl SandboxUser()
    {
        // The unmodified SA also reads these buffers directly, outside the resolver.
        std::strcpy(reinterpret_cast<char*>(gameUser), profile);
        std::strcpy(reinterpret_cast<char*>(gameGallery), gallery);
        std::strcpy(reinterpret_cast<char*>(gameTracks), tracks);
        return reinterpret_cast<char*>(gameUser);
    }

    // Preserve the game's own CRT allocation and file handle ABI at all three .set calls.
    void* __cdecl SettingsOpen(const char* name, const char* mode)
    {
        char cwd[MAX_PATH];
        DWORD n = GetCurrentDirectoryA(MAX_PATH, cwd);
        if (!n || n >= MAX_PATH || lstrcmpiA(cwd, profile) || lstrcmpiA(name, "gta_sa.set"))
            Stop("settings path mismatch");
        auto original = reinterpret_cast<void*(__cdecl*)(const char*, const char*)>(0x538900);
        void* result = original(name, mode);
        DWORD err = GetLastError();
        LogLine("SETTINGS path=%s\\%s mode=%s opened=%d site=%p", cwd, name, mode, result != nullptr,
                __builtin_return_address(0));
        SetLastError(err);
        return result;
    }
    uintptr_t OriginalCall(uintptr_t site, uintptr_t expected)
    {
        uint32_t disp;
        memcpy(&disp, reinterpret_cast<void*>(site + 1), 4);
        auto target = site + 5 + disp;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!DirectsTo(site, target) || !VirtualQuery(reinterpret_cast<void*>(target), &mbi, sizeof(mbi)) ||
            (target != expected &&
             (!GetModuleHandleA("SALF.asi") || mbi.AllocationBase != GetModuleHandleA("SALF.asi"))))
            Stop("unexpected engine call");
        return target;
    }
    // Some very quick key taps begin and end between two 25 Hz pad polls.
    // Buffer only the game's four directional keys in this window, in gameplay.
    struct Tap
    {
        short axis;
        DWORD until;
    };
    Tap taps[2]{};
    HWND labWindow{};
    using Poll = void(__cdecl*)();
    Poll poll;
    bool testMessage = false;
    LRESULT CALLBACK Directional(HWND window, UINT message, WPARAM key, LPARAM data, UINT_PTR id, DWORD_PTR)
    {
        // WindowedMode refreshes the FPS caption periodically. Keep the private
        // instance identifiable even when both windows are visible.
        if (message == WM_SETTEXT && privateCaption)
            return DefSubclassProc(window, message, key, reinterpret_cast<LPARAM>(privateCaption));
        const bool localInput = window == GetForegroundWindow() || testMessage;
        if (!booted && message != WM_NCDESTROY)
            return DefSubclassProc(window, message, key, data);
        if ((message == WM_KEYDOWN || message == WM_SYSKEYDOWN) && !(data & (1 << 30)) && localInput &&
            !*reinterpret_cast<bool*>(sa::addr::MenuActive))
        {
            VcsKey(unsigned(key));
            if (key == VK_F10 && debug::CDebugMenu::Enabled())
                return 0;
        }
        if ((message == WM_CHAR || message == WM_KEYDOWN || message == WM_KEYUP || message == WM_MOUSEWHEEL) &&
            localInput && !*reinterpret_cast<bool*>(sa::addr::MenuActive) && VcsInput(message, unsigned(key)))
            return 0;
        if (message == WM_MOUSEWHEEL && window == GetForegroundWindow() &&
            !*reinterpret_cast<bool*>(sa::addr::MenuActive))
            VcsKey(GET_WHEEL_DELTA_WPARAM(key) > 0 ? VK_OEM_6 : VK_OEM_4);
        if (message == WM_NCDESTROY)
        {
            RemoveWindowSubclass(window, Directional, id);
            labWindow = nullptr;
        }
        else if (message == WM_KILLFOCUS)
        {
            VcsInput(message, 0);
            taps[0] = taps[1] = {};
        }
        else if (message == WM_KEYDOWN && key >= VK_LEFT && key <= VK_DOWN && !(data & (1 << 30)) &&
                 !*reinterpret_cast<bool*>(sa::addr::MenuActive) &&
                 !*reinterpret_cast<unsigned short*>(sa::addr::ControlsDisabled) &&
                 window == GetForegroundWindow())
        {
            unsigned axis = (key == VK_UP || key == VK_DOWN);
            taps[axis] = {short(key == VK_DOWN || key == VK_RIGHT ? 128 : -128), GetTickCount() + 120};
            LogLine("DIRECTION axis=%u value=%d", axis, taps[axis].axis);
        }
        return DefSubclassProc(window, message, key, data);
    }
    extern "C" void VcsTestMessage(UINT message, WPARAM key)
    {
        if (!probe::enabled || !labWindow ||
            (!CFileMgr::HasArgument(" -stories-console-test") && !CFileMgr::HasArgument(" -stories-switch=5")))
            return;
        DWORD pid = 0;
        if (GetWindowThreadProcessId(labWindow, &pid) != GetCurrentThreadId() || pid != GetCurrentProcessId())
            return;
        testMessage = true;
        SendMessageA(labWindow, message, key, 1);
        testMessage = false;
    }

    void __cdecl UpdatePads()
    {
        poll();
        if (!booted)
            return;
        const bool focused = labWindow && GetForegroundWindow() == labWindow;
        if (labWindow && !focused)
        {
            // DirectInput can leave the previous relative motion in SA's
            // CMouseControllerState when the window loses focus.
            constexpr unsigned amountMoved = 0x0C;
            std::memset(reinterpret_cast<void*>(sa::addr::NewMouseControllerState + amountMoved), 0,
                        2 * sizeof(float));
        }
        const bool typing = VcsInput(0, 0);
        const auto& game = Current();
        if (game && !game->m_bStopped)
        {
            auto& trainer = game->m_View.m_Trainer;
            if (game->m_bTestConsole && trainer.Flying())
                game->TestFlightInput();
            else
                trainer.FilterPad(focused, typing || game->m_View.m_bConsole);
            // SA updates the world and camera after polling pads. Move the ped
            // here so both consume the same transform that gets rendered.
            if (trainer.Flying() && game->m_pWorld && !*reinterpret_cast<bool*>(sa::addr::MenuActive) &&
                !*reinterpret_cast<bool*>(sa::addr::CodePause) && !*reinterpret_cast<bool*>(sa::addr::UserPause))
                trainer.AdvanceFlight(*game->m_pWorld, *reinterpret_cast<float*>(sa::addr::TimeStep) * 20.f);
        }
        if (typing || (game && game->m_View.m_Trainer.Flying()))
            taps[0] = taps[1] = {};
        // Like VCS PC's CGame::Process, seek before CWorld evaluates the
        // clumps and the camera. The SCM VM stays on its existing tick.
        VcsUpdateCutscene();
        probe::Pad();
        if (const auto& current = Current();
            current && current->m_pWorld && !current->m_bStopped && current->m_pWorld->m_Vehicles.m_Rider.handle)
            CBoat::FilterRiderInput(*current->m_pWorld);
        VcsMissionPad();
        if (!focused || *reinterpret_cast<bool*>(sa::addr::MenuActive) ||
            *reinterpret_cast<unsigned short*>(sa::addr::ControlsDisabled))
            return;
        short* pad = reinterpret_cast<short*>(sa::addr::PadState);
        DWORD now = GetTickCount();
        for (int i = 0; i < 2; i++)
            if (taps[i].axis)
            {
                if (LONG(taps[i].until - now) <= 0)
                    taps[i] = {};
                else if (!pad[i])
                    pad[i] = taps[i].axis;
            }
    }

    using EntryUpdate = void(__cdecl*)();
    EntryUpdate originalEntryUpdate;
    void __cdecl OnEntryUpdate()
    {
        originalEntryUpdate();
        // Native markers must be submitted before CSpecialFX::Update activates
        // them. The MPACK tick happens after that stage of CGame::Process.
        if (booted)
            VcsEntrances();
    }
    static BOOL CALLBACK FindGameWindow(HWND window, LPARAM result)
    {
        char name[64];
        if (!GetClassNameA(window, name, sizeof(name)) || lstrcmpiA(name, windowClass))
            return TRUE;
        *reinterpret_cast<HWND*>(result) = window;
        return FALSE;
    }

    void __cdecl Frame(void* world)
    {
        // Idle calls SetLightsWithTimeOfDayColour after CGame::Process and audio.
        if (booted)
            VcsLighting(false);
        reinterpret_cast<void(__cdecl*)(void*)>(0x7354E0)(world);
        if (booted)
            VcsLighting(true);
        static DWORD firstThread, samples;
        const DWORD tid = GetCurrentThreadId();
        const unsigned ms = *reinterpret_cast<volatile unsigned*>(sa::addr::TimeInMilliseconds);
        const unsigned frameNo = *reinterpret_cast<volatile unsigned*>(0xB7CB4C);
        if (!samples)
        {
            crash::Arm();
            firstThread = tid;
            HWND w = nullptr;
            EnumThreadWindows(tid, FindGameWindow, reinterpret_cast<LPARAM>(&w));
            DWORD pid = 0;
            if (w && poll && GetWindowThreadProcessId(w, &pid) == tid && pid == GetCurrentProcessId() &&
                SetWindowSubclass(w, Directional, 1, 0))
            {
                labWindow = w;
                if (privateCaption)
                    SetWindowTextW(w, privateCaption);
            }
            LogLine("INPUT local arrow buffering=%d", labWindow != nullptr);
        }
        if (tid != firstThread)
            Stop("Idle thread changed");
        if (probe::enabled)
            sa::CPlayerRules::Test();
        if (hostTest)
        {
            if (!samples)
                LogHostLayout("world");
            probe::TestHost(true);
        }
        if (probe::enabled && !booted && !setup::menu[0x5c])
            probe::TestTitleSwitch(true);
        if (++samples <= 3 || samples % 120 == 0)
        {
            const char* prefix = reinterpret_cast<const char*>(savePrefix);
            if (!playerHost && *prefix &&
                (_strnicmp(prefix, profile, strlen(profile)) || prefix[strlen(profile)] != '\\'))
                Stop("save prefix outside sandbox");
            HMODULE salf = GetModuleHandleA("SALF.asi");
            LogLine("IDLE sample=%lu thread=%lu frame=%u ms=%u SALF=%d api=%d save=%.255s", samples, tid, frameNo,
                    ms, salf != nullptr, salf && GetProcAddress(salf, "SalfApiExport") != nullptr, prefix);
        }
        if (booted)
        {
            // BootstrapPlayer runs before the last native splash draw.
            setup::GetLoadingScreen().ReleaseSplashes();
            VcsTick(ms);
        }
    }

    // Invoke the standard frontend's new-game path in the test profile.
    int __cdecl Front(int event, void* data)
    {
        int result = reinterpret_cast<int(__cdecl*)(int, void*)>(0x619b60)(event, data);
        static unsigned frames;
        if (++frames == 1)
            CheckHost();
        if (hostTest && *reinterpret_cast<int*>(sa::addr::GameState) == 7)
        {
            if (frames == 1)
                LogHostLayout("frontend");
            probe::TestHost(false);
            return result;
        }
        if (strstr(GetCommandLineA(), " -stories-trails-test"))
        {
            probe::TestTrails(frames);
            return result;
        }
        if (frames == 5 && *reinterpret_cast<int*>(sa::addr::GameState) == 7)
        {
            setup::GetLoadingScreen().ReleaseSplashes();
            if (strstr(GetCommandLineA(), " -stories-switch=") && !strstr(GetCommandLineA(), " -stories-from-vcs"))
                return result; // The title-switch probe enters the load page from the running game.
            if (stories::CGenericGameStorage::Probe(" -stories-save-pages") ||
                stories::CGenericGameStorage::Probe(" -stories-save-resume") ||
                stories::CGenericGameStorage::Probe(" -stories-save-delete"))
            {
                reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::SwitchToNewScreen)(
                    setup::menu, stories::CGenericGameStorage::Probe(" -stories-save-delete") ? 10 : 9);
            }
            else if (strstr(GetCommandLineA(), " -stories-menu-test"))
            {
                setup::Inspect();
                reinterpret_cast<setup::MenuCallback>(0x577278 +
                                                      *reinterpret_cast<unsigned*>(0x577274))(setup::menu);
                setup::Inspect();
            }
            else if (strstr(GetCommandLineA(), " -stories-probe") || strstr(GetCommandLineA(), " -stories-auto"))
                setup::GetLoadingScreen().Begin();
        }
        if (frames == 16 && strstr(GetCommandLineA(), " -stories-menu-test"))
        {
            setup::Inspect();
            const bool lcs =
                CFileMgr::HasArgument(" -stories-lcs-test") || CFileMgr::HasArgument(" -stories-lcs-install");
            const int target = lcs ? setup::lcsRow : setup::vcsRow;
            if (setup::screen == 7 && target >= 2)
            {
                setup::row = target;
                bool cancel = false;
                setup::OnOption(setup::menu, nullptr, 0, &cancel, 1);
            }
        }
        if (frames > 16 && CFileMgr::HasArgument(" -stories-lcs-test"))
            probe::RepeatDiagnostic();
        if (frames == 5 || frames == 10 || frames % 180 == 0)
            LogLine("FRONTEND n=%u state=%d menu=%u exit=%u", frames, *reinterpret_cast<int*>(sa::addr::GameState),
                    *reinterpret_cast<BYTE*>(sa::addr::MenuActive), *reinterpret_cast<BYTE*>(0xba67a5));
        return result;
    }
    LONG CALLBACK Diagnose(EXCEPTION_POINTERS* e)
    {
        static int count;
        auto c = e->ContextRecord;
        if (e->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && ++count <= 5)
        {
            // SA CMatrix::Attach saves ESI before dereferencing the RW frame.
            // Record the caller to identify the component whose frame was absent.
            if (c->Eip == 0x59BD39)
            {
                const auto stack = reinterpret_cast<const DWORD*>(c->Esp);
                const auto tib = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
                if (c->Esp >= uintptr_t(tib->StackLimit) &&
                    c->Esp <= uintptr_t(tib->StackBase) - 6 * sizeof(DWORD))
                {
                    // The CMatrix constructor pushes its saved ESI and both arguments.
                    const unsigned depth = stack[1] == 0x59C06B ? 4 : 0;
                    LogLine("FAULT matrix caller=%08lx owner=%08lx frame=%08lx", stack[depth + 1], stack[depth],
                            stack[2]);
                }
            }
            const auto tib = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
            if (c->Esp >= uintptr_t(tib->StackLimit) && c->Esp <= uintptr_t(tib->StackBase) - 32)
            {
                auto stack = reinterpret_cast<const DWORD*>(c->Esp);
                LogLine("FAULT stack %lx %lx %lx %lx %lx %lx %lx %lx", stack[0], stack[1], stack[2], stack[3],
                        stack[4], stack[5], stack[6], stack[7]);
            }
            LogLine("FAULT ip=%08lx memory=%08lx eax=%lx ebx=%lx ecx=%lx edx=%lx esi=%lx edi=%lx state=%d", c->Eip,
                    e->ExceptionRecord->ExceptionInformation[1], c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi,
                    *reinterpret_cast<int*>(sa::addr::GameState));
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    using Initial = void(__thiscall*)(void*);
    Initial initial, restart, gameCamera;

    // US 1.0 CCamera::CamControl after CGarage::FindDoorsWithGarage.
    // SA's fixed offset may point through a wall in a rotated Stories
    // respray bay. Retain its distance and height on the entrance side.
    static void AlignGarageCamera(u8* camera, unsigned offset)
    {
        using namespace sa::addr;
        constexpr uintptr_t FindGarageDoors = 0x449FF0;
        const auto garage = *reinterpret_cast<u8**>(camera + 0x81C);
        if (!camera[0x26] || !camera[0x4E] || !garage || garage[0x4C] != 5 ||
            std::memcmp(garage + 0x44, "VCSG", 4))
            return;
        auto& eye = *reinterpret_cast<CVector*>(FixedSource);
        auto& active = *reinterpret_cast<CVector*>(CamFixedSource + offset);
        static CVector last;
        static const u8* previous = nullptr;
        if (previous == garage && eye.x == last.x && eye.y == last.y && eye.z == last.z)
        {
            active = eye;
            return;
        }

        u8 *first = nullptr, *second = nullptr;
        reinterpret_cast<void(__thiscall*)(void*, u8**, u8**)>(FindGarageDoors)(garage, &first, &second);
        if (!first && !second)
            return;
        auto closedPosition = [](const u8* door)
        {
            auto base = *reinterpret_cast<const u8* const*>(door + ObjectDummy);
            if (!base)
                base = door;
            auto matrix = *reinterpret_cast<const u8* const*>(base + PlaceableMatrix);
            return *reinterpret_cast<const CVector*>(matrix ? matrix + MatrixPosition : base + SimplePosition);
        };
        auto entrance = closedPosition(first ? first : second);
        if (first && second)
            entrance = (entrance + closedPosition(second)) * .5f;

        // The first ten floats of CGarage hold origin, normalised local
        // axes, ceiling, width and depth. Choose the nearest wall normal.
        const auto g = reinterpret_cast<const float*>(garage);
        const CVector a{g[3], g[4], 0.f}, b{g[5], g[6], 0.f};
        const auto centre = CVector{g[0], g[1], g[2]} + (a * g[8] + b * g[9]) * .5f;
        const auto d = entrance - centre;
        const float u = d.x * a.x + d.y * a.y, v = d.x * b.x + d.y * b.y;
        const float distance = std::hypot(eye.x - entrance.x, eye.y - entrance.y);
        if (!(g[8] > 0 && g[9] > 0 && distance > 0) || (std::abs(u) < g[8] * .25f && std::abs(v) < g[9] * .25f))
            return;
        const auto outward =
            std::abs(u) * g[9] > std::abs(v) * g[8] ? a * std::copysign(1.f, u) : b * std::copysign(1.f, v);
        auto position = entrance + outward * distance;
        position.z = eye.z;
        if (CFileMgr::HasArgument(" -stories-probe"))
            LogLine("GARAGE camera old=%.2f,%.2f door=%.2f,%.2f eye=%.2f,%.2f,%.2f", eye.x, eye.y, entrance.x,
                    entrance.y, position.x, position.y, position.z);
        previous = garage;
        active = eye = last = position;
    }

    void __fastcall ProcessGameCamera(void* camera)
    {
        using namespace sa::addr;
        const auto& game = Current();
        if (game && game->m_pWorld && !game->m_bStopped)
        {
            const auto& world = *game->m_pWorld;
            const auto& shot = world.m_Camera;
            const auto index = *reinterpret_cast<const u8*>(ActiveCam);
            const auto offset = index * CamSize;
            if (index < 3 && *reinterpret_cast<const uint16_t*>(CameraMode + offset) == 15 &&
                shot.m_nFixedVehicle < 0 && !world.m_CutsceneMgr.m_bPlaying)
                AlignGarageCamera(static_cast<u8*>(camera), offset);
            if (shot.m_nFixedVehicle > 0 && index < 3 &&
                *reinterpret_cast<const uint16_t*>(CameraMode + offset) == 15 &&
                world.m_Scripts.m_VM.m_nClock - shot.m_nSampleTime < 150)
            {
                // Physics has advanced since the SCM sampled the vehicle.
                // Rebase on the script value every render, never accumulate.
                const auto car = reinterpret_cast<const u8*(__cdecl*)(int)>(GetVehicle)(shot.m_nFixedVehicle);
                const auto matrix = car ? *reinterpret_cast<const u8* const*>(car + PlaceableMatrix) : nullptr;
                if (matrix)
                {
                    const auto pos = *reinterpret_cast<const CVector*>(matrix + MatrixPosition);
                    const auto delta = pos - shot.m_ScriptTarget;
                    auto& eye = *reinterpret_cast<CVector*>(CamFixedSource + offset);
                    eye = shot.m_ScriptEye;
                    if (shot.m_bTrackX && std::abs(delta.x) < 2.f)
                        eye.x += delta.x;
                    if (shot.m_bTrackY && std::abs(delta.y) < 2.f)
                        eye.y += delta.y;
                    if (testReverse)
                        LogLine(
                            "REVERSE pos=%.5f,%.5f eye=%.5f,%.5f delta=%.5f,%.5f follow=%d%d pedal=%g,%g gear=%d",
                            pos.x, pos.y, eye.x, eye.y, delta.x, delta.y, shot.m_bTrackX, shot.m_bTrackY,
                            *reinterpret_cast<const float*>(car + VehiclePedals),
                            *reinterpret_cast<const float*>(car + VehiclePedals + 4), car[0x4B4]);
                }
            }
        }
        gameCamera(camera);
    }
    void BootstrapPlayer()
    {
        LogLine("INIT begin id=%u scr=%d world=%d", packId, scrOpened, worldOpened);
        if (lcsSelected)
        {
            auto& image = setup::GetLoadingScreen().m_Image;
            if (packId != lcsPack || !scrOpened || !worldOpened || booted || !image ||
                !Matches(0x468e79, "\x68\x60\x99\xa4\x00") || !Matches(0xa49960 + 32, "LCS5"))
                Stop("LCS pack initialization failed");
            auto& game = Current();
            try
            {
                game = std::make_unique<CGame>(eStory::LCS, fs::path(CFileMgr::Build) / "lcs-runtime.log");
                game->StartLcs(std::move(*image), *reinterpret_cast<unsigned*>(sa::addr::TimeInMilliseconds));
                image.reset();
            }
            catch (const std::exception& error)
            {
                if (game)
                {
                    game->Halt(error);
                    if (!game->m_View.m_Assertion.empty())
                        game->m_View.InspectFailure();
                }
                Stop(error.what());
            }
            if (!*reinterpret_cast<void**>(sa::addr::PlayerPed))
                Stop("LCS player required before camera initialization");
            booted = true;
            LogLine("INIT LCS player ready");
            return;
        }
        if (packId != vcsPack || !scrOpened || !worldOpened || booted)
            Stop("mission pack did not initialize");
        if (!Matches(0x468e79, "\x68\x60\x99\xa4\x00") || !Matches(0xa49960 + 32, "VCS4"))
            Stop("VCSBOOT was not executed");
        LogLine("PACK VCSBOOT marker=VCS4 ok");
        booted = true;

        VcsTick(*reinterpret_cast<unsigned*>(sa::addr::TimeInMilliseconds));
        if (!*reinterpret_cast<void**>(sa::addr::PlayerPed))
            Stop("player required before camera initialization");
        LogLine("INIT player ready");
    }
    void __fastcall InitialCamera(void* camera)
    {
        // SALF calls both Init and ReInitGameObjectVariables on a title switch.
        // The latter discards the temporary player pool. Wait for its fresh SCR.SCM
        // before creating the Stories session or giving the camera a player reference.
        if ((selected || lcsSelected) && pendingWorldRestart)
        {
            LogLine("INIT deferring %s player until SALF restart", lcsSelected ? "LCS" : "VCS");
            scrOpened = false;
            return;
        }
        if (selected || lcsSelected)
            BootstrapPlayer();
        initial(camera);
    }
    void __fastcall RestartCamera(void* camera)
    {
        // Both script-only restarts and the last stage of a title switch arrive here.
        if ((selected || lcsSelected) && !booted)
        {
            LogLine("INIT restart pending=%d", !CGenericGameStorage::ms_PendingLoad.empty());
            pendingWorldRestart = false;
            BootstrapPlayer();
        }
        restart(camera);
        CTxdStore::AfterWorldChange();
    }
    int __cdecl InitDeviceEvent(int event, void* data)
    {
        crash::Arm();
        LogLine("DEVICE initialization monitors=%d resolution=%dx%d", GetSystemMetrics(SM_CMONITORS),
                GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
        auto status = reinterpret_cast<int(__cdecl*)(int, void*)>(0x619b60)(event, data);
        LogLine("DEVICE event=%d status=%d d3d=%p err=%lu", event, status,
                *reinterpret_cast<void**>(sa::addr::D3DDevice), GetLastError());
        return status;
    }
    namespace
    {
        bool(__cdecl* shutdownGame)();
        void(__thiscall* shutdownAudio)(void*);
        bool exiting = false;

        void PrepareExit()
        {
            if (exiting)
                return;
            exiting = true;
            const auto start = GetTickCount();
            auto& loading = setup::GetLoadingScreen();
            LogLine("EXIT begin pack=%u booted=%d loading=%d", packId, booted, int(loading.m_Phase.load()));
            loading.Shutdown();
            // SA deletes the track table in CTrain::Shutdown. Restore borrowed nodes
            // while the vehicle pools, script engine, audio and RenderWare are still live.
            EndStorySession(eSessionEnd::Exit);
            LogLine("EXIT session released ms=%lu", GetTickCount() - start);
        }

        bool __cdecl OnGameShutdown()
        {
            if (booted)
                CTxdStore::PrepareShutdown();
            PrepareExit();
            const bool result = shutdownGame();
            LogLine("EXIT game shutdown returned");
            return result;
        }

        void __fastcall OnAudioShutdown(void* engine, void*)
        {
            // WinMain skips CGame::Shutdown when quitting from the frontend.
            PrepareExit();
            shutdownAudio(engine);
            CGameAudio::ReleaseBanks();
            LogLine("EXIT audio shutdown returned");
        }
    } // namespace

    // A named handle reserves the profile before SA creates its own window event.
    // Windows releases both when this process exits, including after a crash.
    static bool ReserveInstance(const char* name)
    {
        char key[80];
        snprintf(key, sizeof(key), "Local\\%s Profile", name);
        HANDLE slot = CreateMutexA(nullptr, FALSE, key);
        if (!slot)
            Stop("profile reservation");
        if (GetLastError() != ERROR_ALREADY_EXISTS)
            return true;
        CloseHandle(slot);
        return false;
    }

    static void SelectInstance()
    {
        if (!CFileMgr::HasArgument(" -stories-multi") && ReserveInstance(windowClass))
            return;
        static char name[29], build[MAX_PATH], user[MAX_PATH], regression[MAX_PATH];
        static wchar_t caption[29];
        const bool lcs = CFileMgr::HasArgument(" -stories-lcs-story");
        for (unsigned slot = 1;; ++slot)
        {
            const bool probe = CFileMgr::HasArgument(" -stories-probe");
            snprintf(name, sizeof(name), "SASR %s %s %u", lcs ? "LCS" : "VCS", probe ? "Test" : "Play", slot);
            if (!ReserveInstance(name))
                continue;
            snprintf(build, sizeof(build), "%s\\%s-%s", TEST_ROOT, lcs ? "lcs" : "vcs", probe ? "test" : "play");
            if (slot > 1)
                snprintf(build + strlen(build), sizeof(build) - strlen(build), "-%u", slot);
            break;
        }
        snprintf(user, sizeof(user), "%s\\userfiles", build);
        snprintf(regression, sizeof(regression), "%s\\save-regression", build);
        for (auto path : {build, user})
        {
            CreateDirectoryA(path, nullptr);
            if (!RegularDirectory(path))
                Stop("instance directory");
        }
        CFileMgr::MultiInstance = true;
        CFileMgr::Build = build;
        CFileMgr::Profile = user;
        CFileMgr::Regression = regression;
        instanceName = name;
        MultiByteToWideChar(CP_ACP, 0, name, -1, caption, std::size(caption));
        privateCaption = caption;
    }

    static int __cdecl CheckInstance()
    {
        // SA uses APP_CLASS both for its named event and for RegisterClass.
        // WindowedMode requires the installed class, so scope the unique name
        // to the event check and restore the class before Win32_InitApplication.
        auto& appClass = *reinterpret_cast<const char**>(0x8d6224);
        appClass = instanceName;
        const int running = reinterpret_cast<int(__cdecl*)()>(0x7468e0)();
        appClass = windowClass;
        return running;
    }

    static void IsolateModLoader()
    {
        // MenuExtender's ControllerBlockManager stores heap pointers in a named
        // mapping. Only the mapping name in this copy of Mod Loader 0.3.7 changes.
        auto base = reinterpret_cast<BYTE*>(GetModuleHandleA("modloader.asi"));
        if (!base)
            return;
        const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
        if (nt->FileHeader.TimeDateStamp != 0x5a5e2be0 || nt->OptionalHeader.SizeOfImage != 0xb2000)
            Stop("unexpected Mod Loader version");
        constexpr char key[] = "GTA_PLUGIN_SDK";
        auto name = reinterpret_cast<char*>(base + 0x77c0c);
        if (memcmp(name, key, sizeof(key)))
            Stop("unexpected Mod Loader controller name");
        DWORD old, ignored;
        if (!VirtualProtect(name, sizeof(key), PAGE_READWRITE, &old))
            Stop("Mod Loader controller access");
        snprintf(name, sizeof(key), "SASR_%08lX", GetCurrentProcessId());
        if (!VirtualProtect(name, sizeof(key), old, &ignored))
            Stop("Mod Loader controller protection");
        LogLine("INSTANCE Mod Loader controller=%s", name);
    }

    static void SelectLab(const char* root, const char* name, const wchar_t* caption)
    {
        static char executable[MAX_PATH], user[MAX_PATH], regression[MAX_PATH];
        snprintf(executable, sizeof(executable), "%s\\SASR.exe", root);
        exe = executable;
        windowClass = name;
        privateCaption = caption;
        CFileMgr::Lab = CFileMgr::Build = root;
        snprintf(user, sizeof(user), "%s\\userfiles", root);
        snprintf(regression, sizeof(regression), "%s\\save-regression", root);
        CFileMgr::Profile = user;
        CFileMgr::Regression = regression;
    }

    static bool SelectPlayer(const char* path, HMODULE self)
    {
        const auto slash = strrchr(path, '\\');
        if (!slash || lstrcmpiA(slash + 1, "gta_sa.exe") || slash - path > MAX_PATH - 64 ||
            GetModuleHandleA("samp.dll") || GetModuleHandleA("core.dll") || GetModuleHandleA("mta.dll") ||
            CFileMgr::HasArgument(" -stories-"))
            return false;
        static char image[MAX_PATH], root[MAX_PATH], logs[MAX_PATH];
        strcpy(image, path);
        memcpy(root, path, slash - path);
        exe = image;
        if (!RegularDirectory(root))
            return false;
        char plugin[MAX_PATH], expected[MAX_PATH];
        const DWORD n = GetModuleFileNameA(self, plugin, MAX_PATH);
        snprintf(expected, MAX_PATH, "%s\\scripts\\SASR.asi", root);
        if (!n || n >= MAX_PATH || lstrcmpiA(plugin, expected))
            return false;
        if (!SupportedGame() || !RequireSalf(root))
            return false;
        snprintf(logs, MAX_PATH, "%s\\SASR", root);
        CreateDirectoryA(logs, nullptr);
        if (!RegularDirectory(logs))
            return false;
        CFileMgr::Lab = root;
        CFileMgr::Build = logs;
        // Let SA initialise its original user directory. Only the two Stories
        // file prefixes and the verified mission pack files are ours.
        CFileMgr::Profile = reinterpret_cast<const char*>(gameUser);
        windowClass = "Grand theft auto San Andreas";
        playerHost = true;
        return true;
    }

    void Attach(HMODULE self)
    {
        char path[MAX_PATH]{};
        DWORD n = GetModuleFileNameA(nullptr, path, MAX_PATH);
        // Never accept a directory from the command line or the environment.
        if (!n || n >= MAX_PATH)
            return;
        if (!lstrcmpiA(path, TEST_ROOT "\\play\\SASR.exe"))
            SelectLab(TEST_ROOT "\\play", "SASR LCS Play", L"SASR LCS Play");
        else if (!lstrcmpiA(path, TEST_ROOT "\\drive\\SASR.exe"))
            SelectLab(TEST_ROOT "\\drive", "SASR LCS Drive", L"SASR LCS Drive");
        else if (!lstrcmpiA(path, TEST_ROOT "\\standalone\\SASR.exe"))
            SelectLab(TEST_ROOT "\\standalone", "SASR Standalone", L"SASR Standalone");
        else if (!lstrcmpiA(path, TEST_ROOT "\\integrated\\SASR.exe"))
            SelectLab(TEST_ROOT "\\integrated", "SASR Integrated", L"SASR Integrated");
        else if (lstrcmpiA(path, exe) && !SelectPlayer(path, self))
            return;
        hostTest = CFileMgr::HasArgument(" -stories-host-test");
        char scripts[MAX_PATH], asi[MAX_PATH], logPath[MAX_PATH];
        snprintf(scripts, MAX_PATH, "%s\\scripts", CFileMgr::Lab);
        snprintf(asi, MAX_PATH, "%s\\SASR.asi", scripts);
        if (!RegularDirectory(CFileMgr::Lab) || !RegularDirectory(scripts))
            return;
        crash::Install(self, CFileMgr::HasArgument(" -stories-background-test"));
        if (!playerHost && (!RegularDirectory("D:\\dev") || !RegularDirectory("D:\\dev\\salf_ext") ||
                            !RegularDirectory("D:\\dev\\salf_ext\\build") || !RegularDirectory(TEST_ROOT)))
            Stop("sandbox directory");
        if (!lstrcmpiA(path, TEST_ROOT "\\SASR.exe"))
            SelectInstance();
        snprintf(logPath, MAX_PATH, "%s\\host.log",
                 playerHost || CFileMgr::MultiInstance ? CFileMgr::Build : CFileMgr::Lab);
        snprintf(gallery, MAX_PATH, "%s\\Gallery", profile);
        snprintf(tracks, MAX_PATH, "%s\\User Tracks", profile);
        file = CreateFileA(logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                           FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (!PlainFile(file))
        {
            file = INVALID_HANDLE_VALUE;
            if (playerHost)
                return;
            Stop("bad log");
        }
        LogLine("HOST attaching pid=%lu thread=%lu", GetCurrentProcessId(), GetCurrentThreadId());
        n = GetModuleFileNameA(self, path, MAX_PATH);
        if (!n || n >= MAX_PATH || lstrcmpiA(path, asi))
            Stop("wrong plugin path");
        if (!playerHost && !SupportedGame())
            Stop("unexpected executable");
        LogLine("HOST US 1.0 %s", sa::addr::hoodlum ? "HOODLUM" : "Compact");
        if (hostTest)
            LogHostLayout("attach");
        if (!playerHost)
        {
            if (!RegularDirectory(profile))
                Stop("create sandbox userfiles before launch");
            CreateDirectoryA(gallery, nullptr);
            CreateDirectoryA(tracks, nullptr);
            if (!RegularDirectory(gallery) || !RegularDirectory(tracks))
                Stop("bad profile directories");
        }
        if (*reinterpret_cast<char*>(gameUser) || *reinterpret_cast<char*>(savePrefix))
            Stop("late load, user directory already initialized");
        constexpr uintptr_t opens[] = {0x7489A4, 0x57C676, 0x57C906};
        if ((!Matches(0x744FB0, "\x83\xec\x0c\x8d\x44\x24\x00\x50\x68\x19\x00\x02\x00") &&
             !Matches(0x744FB0, "\x83\xec\x0c\x8d\x44\x24\x00\x50\xe9\x4a\x18\xcc\xff")) ||
            !DirectsTo(0x538860, 0x744FB0) || !DirectsTo(0x747470, 0x744FB0) || !DirectsTo(0x747476, 0x619040) ||
            !DirectsTo(0x619075, 0x744FB0) ||
            !Matches(0x53E990, "\x8b\x15\x38\x70\xc1\x00\x52\xe8\x44\x6b\x1f\x00"))
            Stop("unexpected SA instructions");
        for (auto addr : opens)
            if (!Matches(addr - 5, "\x68\x74\x56\x86\x00") || !DirectsTo(addr, 0x538900))
                Stop("unexpected settings call");
        // Use a distinct Win32 class and application singleton for this installation.
        // Keep the engine's single-instance check intact within our own profile.
        auto& appClass = *reinterpret_cast<const char**>(0x8d6224);
        if (!Matches(0x7468e0, "\xa1\x24\x62\x8d\x00") || strcmp(appClass, "Grand theft auto San Andreas"))
            Stop("unexpected application identity");
        if (!playerHost)
            appClass = windowClass;
        if (instanceName)
        {
            if (!DirectsTo(0x74872d, 0x7468e0))
                Stop("unexpected instance check");
            Branch(0x74872d, uintptr_t(&CheckInstance), 0xe8);
            LogLine("INSTANCE name=%s resources=%s", instanceName, CFileMgr::Lab);
            IsolateModLoader();
        }
        if (CFileMgr::HasArgument(" -stories-background-test"))
            MuteTestAudio();
        if (!playerHost)
        {
            SandboxUser();
            Branch(0x744FB0, uintptr_t(&SandboxUser), 0xe9);
            for (auto addr : opens)
                Branch(addr, uintptr_t(&SettingsOpen), 0xe8);
            if (!RequireSalf(CFileMgr::Lab))
                return;
        }
        PrivateStreamQueue();
        SyncStreamQueue();
        NativeDepth();
        InstallMovingControl();
        // Shared skinned clump creation only. UV animations also use the generic RW function.
        if (DirectsTo(sa::addr::ClumpSetAnimCall, sa::addr::RtAnimSetCurrentAnim) &&
            Matches(sa::addr::ClumpSetAnimCall + 5, "\x83\xc4\x1c\xc7\x03\x00\x30\x00\x00\x5b") &&
            Matches(sa::addr::RtAnimSetCurrentAnim, "\x53\x8b\x5c\x24\x0c"))
            Branch(sa::addr::ClumpSetAnimCall, uintptr_t(&SetClumpAnimation), 0xe8);
        else
            LogLine("ANIM_BLEND existing or unrecognised clump initialiser retained");
        if (DirectsTo(sa::addr::EntryDoorOffsetCall, sa::addr::ComputeAnimDoorOffsets))
            Branch(sa::addr::EntryDoorOffsetCall, uintptr_t(&EntryDoorOffset), 0xe8);
        else
            LogLine("Existing vehicle door offset override retained");
        constexpr uintptr_t gatesSite = 0x53c0bc;
        if (!Matches(gatesSite, "\xe8"))
            Stop("unexpected entry/exit update call");
        uint32_t gateDisp;
        memcpy(&gateDisp, reinterpret_cast<void*>(gatesSite + 1), 4);
        originalEntryUpdate = reinterpret_cast<EntryUpdate>(gatesSite + 5 + gateDisp);
        Branch(gatesSite, uintptr_t(&OnEntryUpdate), 0xe8);
        AddVectoredExceptionHandler(1, Diagnose);
        for (auto site : {0x53bc80u, 0x53bcc4u, 0x53bcc9u, 0x53bcd3u, 0x748cfbu, 0x46a000u, 0x52b730u})
            LogLine("SITE %x byte=%02x target=%08x", site, *reinterpret_cast<BYTE*>(site),
                    site + 5 + *reinterpret_cast<unsigned*>(site + 1));
        MountPack();
        CTxdStore::Install();
        // Chain SALF's exit handler. These two WinMain calls are never used for restarts.
        shutdownGame =
            reinterpret_cast<decltype(shutdownGame)>(OriginalCall(sa::addr::ExitGameCall, sa::addr::GameShutdown));
        shutdownAudio = reinterpret_cast<decltype(shutdownAudio)>(
            OriginalCall(sa::addr::ExitAudioCall, sa::addr::AudioShutdown));
        Branch(sa::addr::ExitGameCall, uintptr_t(&OnGameShutdown), 0xe8);
        Branch(sa::addr::ExitAudioCall, uintptr_t(&OnAudioShutdown), 0xe8);
        setup::Hook();
        sa::CPlayerRules::Install();
        sa::CVehicleFeatures::Install();
        CGameAudio::Install();
        sa::CTransit::InstallAircraft();
        sa::CRadio::Install();
        setup::CLoadingScreen::InstallSplashDraw();
        InstallPostEffects();
        InstallEntityLights();
        CWaterRender::Install();
        InstallVehicleRender();
        InstallBuildingRender();
        InstallPedRender();
        CRadar::Install();
        probe::Install();
        if (DirectsTo(0x748847, 0x619b60))
            Branch(0x748847, uintptr_t(&InitDeviceEvent), 0xe8);
        // Preserve the original SALF/SA chain independently at both camera calls.
        initial = reinterpret_cast<Initial>(OriginalCall(sa::addr::InitialCameraCall, sa::addr::CameraProcess));
        restart = reinterpret_cast<Initial>(OriginalCall(sa::addr::RestartCameraCall, sa::addr::CameraProcess));
        gameCamera = reinterpret_cast<Initial>(OriginalCall(sa::addr::GameCameraCall, sa::addr::CameraProcess));
        Branch(sa::addr::GameCameraCall, uintptr_t(&ProcessGameCamera), 0xe8);
        Branch(sa::addr::InitialCameraCall, uintptr_t(&InitialCamera), 0xe8);
        Branch(sa::addr::RestartCameraCall, uintptr_t(&RestartCamera), 0xe8);
        Branch(0x53E997, uintptr_t(&Frame), 0xe8);
        if (DirectsTo(0x53bee6, 0x541dd0))
        {
            poll = reinterpret_cast<Poll>(0x541dd0);
            Branch(0x53bee6, uintptr_t(&UpdatePads), 0xe8);
        }
        if (!DirectsTo(0x748cc2, 0x619b60))
            Stop("unexpected frontend");
        Branch(0x748cc2, uintptr_t(&Front), 0xe8);
        // The initial state draws the EAX and NVIDIA cards before the movie states.
        // Enter frontend loading before any splash arguments are pushed. SA still
        // initializes its own loading screen and the normal SALF title selector.
        constexpr uintptr_t logoCards = 0x748AA8, logoMovies = 0x748AE7, loadFrontend = 0x748C0D;
        if (!Matches(logoMovies, "\x89\x3d\xc0\xd4\xc8\x00") || !Matches(loadFrontend, "\xa1\xd8\x20\xc9\x00") ||
            !DirectsTo(0x748C23, 0x5902B0))
            Stop("unexpected frontend loading state");
        const bool skipCards = !CFileMgr::HasArgument(" -stories-show-logos") && Matches(logoCards, "\x53\x57") &&
                               DirectsTo(0x748AAA, 0x5900B0) && DirectsTo(0x748AC8, 0x5900B0);
        Branch(skipCards ? logoCards : logoMovies, loadFrontend, 0xe9);
        LogLine("STARTUP logo_cards=%s movies=skip", skipCards ? "skip" : "original");
        LogLine("HOST installed profile=%s idle=0x53E997 SALF_at_attach=%d", profile,
                GetModuleHandleA("SALF.asi") != nullptr);
    }

} // namespace stories::host
