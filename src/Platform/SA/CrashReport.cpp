#include "Platform/SA/CrashReport.h"
#include "Platform/SA/Host.h"
#include "Core/Game.h"
#include "Platform/SALF/Settings.h"
#include <dbghelp.h>
#include <shellapi.h>
#include <cstdarg>
#include <exception>

namespace stories::host::crash
{
    namespace
    {
        // One request for the lifetime of this process. The faulting thread stays
        // alive until the reporter has finished with its stack and exception data.
        HMODULE plugin;
        HANDLE request, worker, interactive;
        DWORD workerId, threadId, exitCode;
        LONG owner, ready;
        bool silent;
        EXCEPTION_RECORD record;
        CONTEXT registers;
        char reason[512], folder[MAX_PATH], report[16384];
        size_t length;
        SRWLOCK snapshotLock = SRWLOCK_INIT;
        char snapshot[512] = "Startup (no frame yet)";
        FILETIME started;

        void Append(const char* format, ...)
        {
            va_list args;
            va_start(args, format);
            vsnprintf(report + length, sizeof(report) - length, format, args);
            va_end(args);
            length += strlen(report + length);
        }

        void Address(DWORD ip)
        {
            Append("0x%08lX", ip);
            MEMORY_BASIC_INFORMATION info{};
            char path[MAX_PATH]{};
            if (VirtualQuery(reinterpret_cast<void*>(ip), &info, sizeof(info)) && info.Type == MEM_IMAGE &&
                GetModuleFileNameA(static_cast<HMODULE>(info.AllocationBase), path, MAX_PATH) &&
                path[MAX_PATH - 1] == 0)
            {
                const char* file = strrchr(path, '\\');
                Append("  %s+0x%08lX", file ? file + 1 : path, ip - DWORD(info.AllocationBase));
            }
            Append("\r\n");
        }

        const char* Description(DWORD code)
        {
            switch (code)
            {
            case EXCEPTION_ACCESS_VIOLATION:
                return "Access violation";
            case EXCEPTION_IN_PAGE_ERROR:
                return "In-page error";
            case EXCEPTION_INT_DIVIDE_BY_ZERO:
                return "Integer division by zero";
            case EXCEPTION_FLT_DIVIDE_BY_ZERO:
                return "Floating-point division by zero";
            case EXCEPTION_ILLEGAL_INSTRUCTION:
                return "Illegal instruction";
            case EXCEPTION_STACK_OVERFLOW:
                return "Stack overflow";
            case EXCEPTION_BREAKPOINT:
                return "Breakpoint";
            case 0xE06D7363:
                return "Unhandled C++ exception";
            default:
                return "Unhandled exception";
            }
        }

        void Describe()
        {
            if (*reason)
                Append("Host stopped: %s\r\nExit code: 0x%08lX\r\n", reason, exitCode);
            else
            {
                Append("%s (0x%08lX)\r\nFault address: ", Description(exitCode), exitCode);
                Address(DWORD(record.ExceptionAddress));
                if ((exitCode == EXCEPTION_ACCESS_VIOLATION || exitCode == EXCEPTION_IN_PAGE_ERROR) &&
                    record.NumberParameters >= 2)
                {
                    const auto op = record.ExceptionInformation[0];
                    Append("Memory %s at 0x%08lX\r\n",
                           op == 0   ? "read"
                           : op == 1 ? "write"
                           : op == 8 ? "execute"
                                     : "access",
                           DWORD(record.ExceptionInformation[1]));
                }
            }
            if (TryAcquireSRWLockShared(&snapshotLock))
            {
                Append("Last frame: %s\r\n", snapshot);
                ReleaseSRWLockShared(&snapshotLock);
            }
            const auto base = reinterpret_cast<BYTE*>(plugin);
            const auto nt =
                reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
            Append("SASR.asi x86  PE %08lX  image size 0x%lX  base 0x%08lX\r\nPID %lu  TID %lu\r\n",
                   nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage, DWORD(plugin),
                   GetCurrentProcessId(), threadId);
            if (*reason)
                return;
            const auto& c = registers;
            Append("\r\nEIP %08lX   ESP %08lX   EBP %08lX   EFLAGS %08lX\r\n"
                   "EAX %08lX   EBX %08lX   ECX %08lX   EDX %08lX\r\nESI %08lX   EDI %08lX\r\n"
                   "\r\nCall stack (x86 frame pointers, best effort)\r\n",
                   c.Eip, c.Esp, c.Ebp, c.EFlags, c.Eax, c.Ebx, c.Ecx, c.Edx, c.Esi, c.Edi);
            Address(c.Eip);
            DWORD frame = c.Ebp;
            int depth = 0;
            while (depth < 24 && frame >= c.Esp && frame - c.Esp < 0x1000000 && !(frame & 3))
            {
                DWORD pair[2];
                if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(frame), pair, sizeof(pair),
                                       nullptr) ||
                    !pair[1])
                    break;
                Address(pair[1]);
                ++depth;
                if (pair[0] <= frame)
                    break;
                frame = pair[0];
            }
            // Optimized x86 code can use EBP as an ordinary register.
            if (!depth)
            {
                DWORD stack[96];
                if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(c.Esp), stack, sizeof(stack),
                                       nullptr))
                    return;
                Append("Executable addresses on stack (unverified, may include data)\r\n");
                for (DWORD word : stack)
                {
                    MEMORY_BASIC_INFORMATION info{};
                    if (VirtualQuery(reinterpret_cast<void*>(word), &info, sizeof(info)) &&
                        info.Type == MEM_IMAGE &&
                        (info.Protect &
                         (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
                    {
                        Address(word);
                        if (++depth == 12)
                            break;
                    }
                }
            }
        }

        // SALF also records hangs and first-chance events. Only accept a
        // complete minidump with the same process and exception identity.
        bool MatchesDump(HANDLE file)
        {
            LARGE_INTEGER size;
            if (!GetFileSizeEx(file, &size) || size.QuadPart < sizeof(MINIDUMP_HEADER) || size.QuadPart > LONG_MAX)
                return false;
            auto read = [&](DWORD offset, auto& value)
            {
                DWORD bytes;
                return uint64_t(offset) + sizeof(value) <= size.LowPart &&
                       SetFilePointer(file, offset, nullptr, FILE_BEGIN) == offset &&
                       ReadFile(file, &value, sizeof(value), &bytes, nullptr) && bytes == sizeof(value);
            };
            MINIDUMP_HEADER header{};
            if (!read(0, header) || header.Signature != MINIDUMP_SIGNATURE || header.NumberOfStreams > 128 ||
                LOWORD(header.Version) != MINIDUMP_VERSION ||
                header.StreamDirectoryRva + uint64_t(header.NumberOfStreams) * sizeof(MINIDUMP_DIRECTORY) >
                    size.LowPart)
                return false;
            bool process = false, exception = false, threads = false;
            for (DWORD i = 0; i < header.NumberOfStreams; ++i)
            {
                MINIDUMP_DIRECTORY dir;
                if (!read(header.StreamDirectoryRva + i * sizeof(dir), dir) ||
                    uint64_t(dir.Location.Rva) + dir.Location.DataSize > size.LowPart)
                    return false;
                if (dir.StreamType == MiscInfoStream)
                {
                    MINIDUMP_MISC_INFO misc;
                    process = dir.Location.DataSize >= sizeof(misc) && read(dir.Location.Rva, misc) &&
                              (misc.Flags1 & MINIDUMP_MISC1_PROCESS_ID) && misc.ProcessId == GetCurrentProcessId();
                }
                if (dir.StreamType == ThreadListStream)
                    threads = dir.Location.DataSize >= sizeof(MINIDUMP_THREAD_LIST);
                if (dir.StreamType == ExceptionStream)
                {
                    MINIDUMP_EXCEPTION_STREAM event;
                    exception = dir.Location.DataSize >= sizeof(event) && read(dir.Location.Rva, event) &&
                                event.ThreadId == threadId && event.ExceptionRecord.ExceptionCode == exitCode &&
                                event.ExceptionRecord.ExceptionAddress == DWORD(record.ExceptionAddress) &&
                                event.ThreadContext.DataSize >= sizeof(CONTEXT) &&
                                uint64_t(event.ThreadContext.Rva) + event.ThreadContext.DataSize <= size.LowPart;
                }
            }
            return process && exception && threads;
        }

        bool ExistingDump()
        {
            char path[MAX_PATH];
            constexpr char pattern[] = "%s\\scripts\\SALF\\Dumps\\%s";
            if (snprintf(path, MAX_PATH, pattern, CFileMgr::Lab, "SALF-crash-*.Dumps") >= MAX_PATH)
                return false;
            WIN32_FIND_DATAA entry;
            HANDLE search = FindFirstFileA(path, &entry);
            if (search == INVALID_HANDLE_VALUE)
                return false;
            bool found = false;
            do
            {
                if (CompareFileTime(&entry.ftLastWriteTime, &started) < 0 ||
                    (entry.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
                    snprintf(path, MAX_PATH, pattern, CFileMgr::Lab, entry.cFileName) >= MAX_PATH)
                    continue;
                auto file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                        FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
                if (file != INVALID_HANDLE_VALUE)
                {
                    found = MatchesDump(file);
                    CloseHandle(file);
                }
            } while (!found && FindNextFileA(search, &entry));
            FindClose(search);
            if (found)
                Append("Minidump (SALF): %s\r\n", path);
            return found;
        }

        HANDLE CreateOutput(const char* extension, char* path)
        {
            for (unsigned i = 0; i < 100; ++i)
            {
                if (snprintf(path, MAX_PATH, "%s\\SASR-%08lX%08lX-%lu-%lu-%u.%s", folder, started.dwHighDateTime,
                             started.dwLowDateTime, GetCurrentProcessId(), threadId, i, extension) >= MAX_PATH)
                {
                    SetLastError(ERROR_FILENAME_EXCED_RANGE);
                    break;
                }
                HANDLE file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                                          FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS)
                    return file;
            }
            return INVALID_HANDLE_VALUE;
        }

        void Save(bool early)
        {
            SYSTEMTIME now;
            GetLocalTime(&now);
            Append("%04u-%02u-%02u %02u:%02u:%02u local\r\n\r\n", now.wYear, now.wMonth, now.wDay, now.wHour,
                   now.wMinute, now.wSecond);
            if (snprintf(folder, MAX_PATH, "%s\\CrashReports", CFileMgr::Lab) >= MAX_PATH)
            {
                *folder = 0;
                Append("Report and minidump unavailable (path too long).\r\n");
                return;
            }
            CreateDirectoryA(folder, nullptr);
            if (!RegularDirectory(folder))
            {
                Append("Cannot save report or minidump in %s (directory unavailable).\r\n", folder);
                *folder = 0;
                return;
            }
            char path[MAX_PATH];
            HANDLE text = CreateOutput("txt", path);
            DWORD bytes;
            if (text == INVALID_HANDLE_VALUE)
                Append("Text report unavailable (error %lu).\r\n", GetLastError());
            else
            {
                Append("Report: %s\r\n", path);
                if (!WriteFile(text, report, DWORD(length), &bytes, nullptr) || bytes != length)
                    Append("Text report incomplete (error %lu).\r\n", GetLastError());
            }
            const size_t saved = length;
            if (early)
                Append("Reporter unavailable during initialization. No minidump.\r\n");
            else if (*reason || !ExistingDump())
            {
                HANDLE dump = CreateOutput("dmp", path);
                EXCEPTION_POINTERS pointers{&record, &registers};
                MINIDUMP_EXCEPTION_INFORMATION event{threadId, &pointers, FALSE};
                if (dump == INVALID_HANDLE_VALUE ||
                    !MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dump, MiniDumpWithThreadInfo,
                                       *reason ? nullptr : &event, nullptr, nullptr))
                    Append("Minidump failed (error 0x%08lX).\r\n", GetLastError());
                else
                    Append("Minidump: %s\r\n", path);
                if (dump != INVALID_HANDLE_VALUE)
                    CloseHandle(dump);
            }
            if (text != INVALID_HANDLE_VALUE)
            {
                if (!WriteFile(text, report + saved, DWORD(length - saved), &bytes, nullptr) ||
                    bytes != length - saved)
                    Append("Text report incomplete (error %lu).\r\n", GetLastError());
                CloseHandle(text);
            }
        }

        bool Copy(HWND window)
        {
            const int count = MultiByteToWideChar(CP_ACP, 0, report, -1, nullptr, 0);
            auto memory = GlobalAlloc(GMEM_MOVEABLE, count * sizeof(wchar_t));
            if (!memory)
                return false;
            auto data = static_cast<wchar_t*>(GlobalLock(memory));
            bool ok = data && MultiByteToWideChar(CP_ACP, 0, report, -1, data, count);
            if (data)
                GlobalUnlock(memory);
            if (ok && OpenClipboard(window))
            {
                ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
                CloseClipboard();
                if (ok)
                    return true;
            }
            GlobalFree(memory);
            return false;
        }

        INT_PTR CALLBACK Dialog(HWND window, UINT msg, WPARAM command, LPARAM)
        {
            if (msg == WM_INITDIALOG)
            {
                SetDlgItemTextA(window, 1001, report);
                EnableWindow(GetDlgItem(window, 1003), *folder != 0);
                SetForegroundWindow(window);
                SetEvent(interactive);
                return TRUE;
            }
            if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(command) == IDCANCEL))
                return EndDialog(window, IDCANCEL);
            if (msg != WM_COMMAND)
                return FALSE;
            switch (LOWORD(command))
            {
            case 1002:
                SetDlgItemTextW(window, 1002, Copy(window) ? L"Copied" : L"Retry Copy");
                return TRUE;
            case 1003:
                if (INT_PTR(ShellExecuteA(window, "open", folder, nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
                    SetDlgItemTextW(window, 1003, L"Open failed");
                return TRUE;
            }
            return FALSE;
        }

        DWORD WINAPI Reporter(void*)
        {
            InterlockedExchange(&ready, 1);
            if (WaitForSingleObject(request, INFINITE) == WAIT_OBJECT_0)
            {
                Describe();
                Save(false);
                if (!*folder)
                    OutputDebugStringA(report);
                if (!silent && DialogBoxParamW(plugin, MAKEINTRESOURCEW(101), nullptr, Dialog, 0) == -1)
                {
                    SetEvent(interactive);
                    MessageBoxA(nullptr, report, "SASR - Game crash (Ctrl+C to copy)",
                                MB_OK | MB_ICONERROR | MB_TOPMOST);
                }
            }
            return 0;
        }

        [[noreturn]] void Exit(DWORD code)
        {
            TerminateProcess(GetCurrentProcess(), code);
            __builtin_trap();
        }

        [[noreturn]] void Capture(EXCEPTION_POINTERS* event, const char* why)
        {
            const DWORD tid = GetCurrentThreadId();
            const LONG first = InterlockedCompareExchange(&owner, LONG(tid), 0);
            if (first)
            {
                if (tid != workerId && DWORD(first) != tid)
                    Sleep(INFINITE);
                Exit(0x56534301);
            }
            threadId = tid;
            if (event)
            {
                record = *event->ExceptionRecord;
                record.ExceptionRecord = nullptr;
                registers = *event->ContextRecord;
                exitCode = record.ExceptionCode;
            }
            else
            {
                exitCode = 0x56534301;
                lstrcpynA(reason, why && *why ? why : "Unspecified host failure", sizeof(reason));
            }
            // DllMain can fail while the loader still prevents the thread from
            // starting. Never wait for a thread that cannot run under that lock.
            if (tid == workerId || !InterlockedCompareExchange(&ready, 0, 0) || !SetEvent(request))
            {
                Append("Early fatal error 0x%08lX PID %lu TID %lu\r\n", exitCode, GetCurrentProcessId(), tid);
                if (event)
                    Append("Address 0x%08lX\r\n", DWORD(record.ExceptionAddress));
                else
                    Append("%s\r\n", reason);
                Save(true);
            }
            else
            {
                const HANDLE handles[] = {worker, interactive};
                // Bound in-process DbgHelp / loader deadlocks, but never time out
                // a player who is still reading the dialog.
                if (WaitForMultipleObjects(2, handles, FALSE, 30000) == WAIT_OBJECT_0 + 1)
                    WaitForSingleObject(worker, INFINITE);
            }
            Exit(exitCode);
        }

        LONG WINAPI Unhandled(EXCEPTION_POINTERS* event)
        {
            Capture(event, nullptr);
        }
    } // namespace

    void Install(void* module, bool background)
    {
        plugin = static_cast<HMODULE>(module);
        silent = background;
        FILETIME end, kernel, user;
        GetProcessTimes(GetCurrentProcess(), &started, &end, &kernel, &user);
        request = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        interactive = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (request && interactive)
            worker = CreateThread(nullptr, 0, Reporter, nullptr, 0, &workerId);
        std::set_terminate([] { Stop("SASR C++ runtime called std::terminate"); });
        Arm();
    }

    void Arm()
    {
        SetUnhandledExceptionFilter(Unhandled);
    }

    void Snapshot()
    {
        // A worker fault must not let the game advance behind a modal report.
        if (InterlockedCompareExchange(&owner, 0, 0))
            Sleep(INFINITE);
        static const char* names[] = {"SA", "III", "VC"};
        const int title = selected || lcsSelected ? -1 : salf::CurrentGame();
        const char* name = lcsSelected               ? "LCS"
                           : selected                ? "VCS"
                           : title >= 0 && title < 3 ? names[title]
                                                     : "Menu / unknown";
        char frame[sizeof(snapshot)];
        int n = snprintf(frame, sizeof(frame), "%s  pack %u", name, packId);
        if (booted && Current() && Current()->m_pScripts && Current()->m_pScripts->m_nTrace)
        {
            const auto& scripts = *Current()->m_pScripts;
            const auto& last = scripts.m_Recent[(scripts.m_nTrace - 1) % scripts.m_Recent.size()];
            const auto& commands = Current()->m_View.m_Names;
            const auto it = commands.find(last.opcode & 0x7fff);
            snprintf(frame + n, sizeof(frame) - n, "  mission %d  PC %u  opcode %04X %s", last.mission, last.pc,
                     last.opcode, it == commands.end() ? "" : it->second.c_str());
        }
        AcquireSRWLockExclusive(&snapshotLock);
        strcpy(snapshot, frame);
        ReleaseSRWLockExclusive(&snapshotLock);
    }

    [[noreturn]] void Stop(const char* why)
    {
        Capture(nullptr, why);
    }
} // namespace stories::host::crash
