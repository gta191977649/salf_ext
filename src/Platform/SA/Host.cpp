#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/Radio.h"
#include "Platform/SA/PlayerRules.h"
#include "Core/GameResources.h"
#include "Core/Game.h"
#include "Platform/SA/AnimInterpolator.h"
#include "Platform/SA/GameAudio.h"
#include "Platform/SA/TxdStore.h"
#include "Platform/SA/WaterRender.h"
#include "Platform/SA/PedRender.h"
#include "Platform/SA/VehicleRender.h"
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
    constexpr char exe[] = TEST_ROOT "\\SALF-STORIES.exe";
    constexpr char asi[] = TEST_ROOT "\\scripts\\SALF.STORIES.asi";
    constexpr auto& profile = CFileMgr::Profile;
    constexpr char gallery[] = TEST_ROOT "\\userfiles\\Gallery";
    constexpr char tracks[] = TEST_ROOT "\\userfiles\\User Tracks";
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

    bool SupportsExtendedModels()
    {
        using namespace sa::addr;
        // CModelInfo::Initialise clears 32000 pointers with rep stosd.
        if (!Matches(ModelTableInit, "\x53\x56\x57\x33\xc0\xb9\x00\x7d\x00\x00\xbf") ||
            !Matches(ModelTableInitOperand + 4, "\xf3\xab") || !Matches(ModelTableInstruction, "\x8b\x14\x8d"))
            return false;
        uintptr_t init, live;
        memcpy(&init, reinterpret_cast<void*>(ModelTableInitOperand), sizeof(init));
        memcpy(&live, reinterpret_cast<void*>(ModelTableOperand), sizeof(live));
        return live && init == live;
    }

    u8* ModelInfo(int saModel)
    {
        using namespace sa::addr;
        if (saModel < 0 || saModel >= CModelBindings::ReservedStart ||
            (saModel >= CModelBindings::ExtendedStart && !SupportsExtendedModels()) ||
            !Matches(ModelTableInstruction, "\x8b\x14\x8d"))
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
        TerminateProcess(GetCurrentProcess(), 0x56534301);
        __builtin_trap();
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

    // File fingerprint for this lab build. Also check the actual in-memory call sites.
    bool Compact()
    {
        auto* base = reinterpret_cast<const BYTE*>(GetModuleHandleA(nullptr));
        if (uintptr_t(base) != 0x400000)
            return false;
        auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
            nt->FileHeader.TimeDateStamp != 0x427101ca || nt->OptionalHeader.SizeOfImage != 0x8b1000 ||
            nt->OptionalHeader.AddressOfEntryPoint != 0x424570)
            return false;
        HANDLE f = CreateFileA(exe, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (f == INVALID_HANDLE_VALUE)
            return false;
        uint32_t h = 2166136261u;
        DWORD total = 0;
        if (PlainFile(f) && GetFileSize(f, nullptr) == 5190656)
        {
            unsigned char buf[8192];
            DWORD n;
            while (ReadFile(f, buf, sizeof(buf), &n, nullptr) && n)
            {
                total += n;
                for (DWORD i = 0; i < n; ++i)
                    h = (h ^ buf[i]) * 16777619u;
            }
        }
        CloseHandle(f);
        return total == 5190656 && h == 0x588b4373u;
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
    static void WriteInstruction(uintptr_t site, const unsigned char (&code)[5])
    {
        auto* dst = reinterpret_cast<void*>(site);
        DWORD old, ignored;
        if (!VirtualProtect(dst, sizeof(code), PAGE_EXECUTE_READWRITE, &old))
            Stop("protect");
        memcpy(dst, code, sizeof(code));
        if (!VirtualProtect(dst, sizeof(code), old, &ignored) ||
            !FlushInstructionCache(GetCurrentProcess(), dst, sizeof(code)))
            Stop("commit");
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
        memcpy(reinterpret_cast<void*>(gameUser), profile, sizeof(profile));
        memcpy(reinterpret_cast<void*>(gameGallery), gallery, sizeof(gallery));
        memcpy(reinterpret_cast<void*>(gameTracks), tracks, sizeof(tracks));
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
        const bool localInput = window == GetForegroundWindow() || testMessage;
        if (!booted && message != WM_NCDESTROY)
            return DefSubclassProc(window, message, key, data);
        if ((message == WM_KEYDOWN || message == WM_SYSKEYDOWN) && !(data & (1 << 30)) && localInput &&
            !*reinterpret_cast<bool*>(sa::addr::MenuActive))
        {
            VcsKey(unsigned(key));
            if (key == VK_F10)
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
            game->m_View.m_Trainer.FilterPad(focused, typing || game->m_View.m_bConsole);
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
            firstThread = tid;
            HWND w = FindWindowA("SALF STORIES Lab", nullptr);
            DWORD pid = 0;
            if (w && poll && GetWindowThreadProcessId(w, &pid) == tid && pid == GetCurrentProcessId() &&
                SetWindowSubclass(w, Directional, 1, 0))
                labWindow = w;
            LogLine("INPUT local arrow buffering=%d", labWindow != nullptr);
        }
        if (tid != firstThread)
            Stop("Idle thread changed");
        if (probe::enabled)
            sa::CPlayerRules::Test();
        if (probe::enabled && !booted && !setup::menu[0x5c])
            probe::TestTitleSwitch(true);
        if (++samples <= 3 || samples % 120 == 0)
        {
            const char* prefix = reinterpret_cast<const char*>(savePrefix);
            if (*prefix && _strnicmp(prefix, TEST_ROOT "\\userfiles\\", sizeof(profile)))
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
        ++frames;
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
            if (c->Eip == 0x534134 && c->Esi)
                LogLine("FAULT missing COL for model=%u", *reinterpret_cast<unsigned short*>(c->Esi + 0x22));
            LogLine("FAULT ip=%08lx memory=%08lx eax=%lx ebx=%lx ecx=%lx edx=%lx esi=%lx edi=%lx state=%d", c->Eip,
                    e->ExceptionRecord->ExceptionInformation[1], c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi,
                    *reinterpret_cast<int*>(sa::addr::GameState));
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    using Initial = void(__thiscall*)(void*);
    Initial initial, restart;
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
        LogLine("DEVICE initialization monitors=%d resolution=%dx%d", GetSystemMetrics(SM_CMONITORS),
                GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
        auto status = reinterpret_cast<int(__cdecl*)(int, void*)>(0x619b60)(event, data);
        LogLine("DEVICE event=%d status=%d d3d=%p err=%lu", event, status,
                *reinterpret_cast<void**>(sa::addr::D3DDevice), GetLastError());
        return status;
    }
    void Attach(HMODULE self)
    {
        char path[MAX_PATH]{};
        DWORD n = GetModuleFileNameA(nullptr, path, MAX_PATH);
        if (!n || n >= MAX_PATH || lstrcmpiA(path, exe))
            return;
        if (!RegularDirectory("D:\\dev") || !RegularDirectory("D:\\dev\\salf_ext") ||
            !RegularDirectory("D:\\dev\\salf_ext\\build") || !RegularDirectory(TEST_ROOT) ||
            !RegularDirectory(TEST_ROOT "\\scripts"))
            Stop("sandbox directory");
        file = CreateFileA(TEST_ROOT "\\host.log", FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (!PlainFile(file))
        {
            file = INVALID_HANDLE_VALUE;
            Stop("bad log");
        }
        LogLine("HOST attaching pid=%lu thread=%lu", GetCurrentProcessId(), GetCurrentThreadId());
        n = GetModuleFileNameA(self, path, MAX_PATH);
        if (!n || n >= MAX_PATH || lstrcmpiA(path, asi))
            Stop("wrong plugin path");
        if (!Compact())
            Stop("unexpected executable");
        if (!RegularDirectory(profile))
            Stop("create sandbox userfiles before launch");
        CreateDirectoryA(gallery, nullptr);
        CreateDirectoryA(tracks, nullptr);
        if (!RegularDirectory(gallery) || !RegularDirectory(tracks))
            Stop("bad profile directories");
        if (*reinterpret_cast<char*>(gameUser) || *reinterpret_cast<char*>(savePrefix))
            Stop("late load, user directory already initialized");
        constexpr uintptr_t opens[] = {0x7489A4, 0x57C676, 0x57C906};
        if (!Matches(0x744FB0, "\x83\xec\x0c\x8d\x44\x24\x00\x50\x68\x19\x00\x02\x00") ||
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
        appClass = "SALF STORIES Lab";
        if (CFileMgr::HasArgument(" -stories-background-test"))
            MuteTestAudio();
        PrivateStreamQueue();
        SyncStreamQueue();
        NativeDepth();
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
        setup::Hook();
        sa::CPlayerRules::Install();
        CGameAudio::Install();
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
        if (probe::enabled && DirectsTo(0x748847, 0x619b60))
            Branch(0x748847, uintptr_t(&InitDeviceEvent), 0xe8);
        // Preserve the original SALF/SA chain independently at both camera calls.
        initial = reinterpret_cast<Initial>(OriginalCall(sa::addr::InitialCameraCall, sa::addr::CameraProcess));
        restart = reinterpret_cast<Initial>(OriginalCall(sa::addr::RestartCameraCall, sa::addr::CameraProcess));
        Branch(sa::addr::InitialCameraCall, uintptr_t(&InitialCamera), 0xe8);
        Branch(sa::addr::RestartCameraCall, uintptr_t(&RestartCamera), 0xe8);
        SandboxUser();
        Branch(0x744FB0, uintptr_t(&SandboxUser), 0xe9);
        for (auto addr : opens)
            Branch(addr, uintptr_t(&SettingsOpen), 0xe8);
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
