#include "Platform/SA/Host.h"
#include "Platform/SA/Addresses.h"
namespace stories::host
{

    // The stock reader can finish between the main thread's sector-count test and
    // its waiter flag store. Serialize those two short sections, never disk I/O.
    struct StreamSlot
    {
        uint32_t offset, sectors;
        void* buffer;
        BYTE reserved, waiting, busy, pad;
        int status;
        HANDLE done;
    };
    static_assert(sizeof(StreamSlot) == 24 && offsetof(StreamSlot, done) == 20);
    SRWLOCK streamLock = SRWLOCK_INIT;
    void __stdcall WaitForRead(StreamSlot* slot)
    {
        AcquireSRWLockExclusive(&streamLock);
        const bool pending = slot->sectors != 0;
        if (pending)
            slot->waiting = 1;
        ReleaseSRWLockExclusive(&streamLock);
        if (pending && WaitForSingleObject(slot->done, INFINITE) != WAIT_OBJECT_0)
            Stop("CdStream wait");
    }
    void __stdcall FinishRead(StreamSlot* slot)
    {
        AcquireSRWLockExclusive(&streamLock);
        slot->sectors = 0;
        slot->busy = 0;
        bool signal = slot->waiting != 0;
        slot->waiting = 0;
        auto done = slot->done;
        ReleaseSRWLockExclusive(&streamLock);
        if (signal && !ReleaseSemaphore(done, 1, nullptr))
            Stop("CdStream completion");
    }
    template <size_t N> void BindStreamSection(uintptr_t at, const char (&expected)[N], uintptr_t fn)
    {
        if (!Matches(at, expected))
            Stop("unexpected CdStream synchronization");
        static_assert(N > 7);
        auto dst = reinterpret_cast<BYTE*>(at);
        DWORD old, ignored;
        if (!VirtualProtect(dst, N - 1, PAGE_EXECUTE_READWRITE, &old))
            Stop("CdStream synchronization protection");
        dst[0] = 0x56; // push esi (current stream slot)
        dst[1] = 0xe8;
        uint32_t rel = fn - (at + 6);
        memcpy(dst + 2, &rel, 4);
        memset(dst + 6, 0x90, N - 7);
        if (!VirtualProtect(dst, N - 1, old, &ignored) || !FlushInstructionCache(GetCurrentProcess(), dst, N - 1))
            Stop("CdStream synchronization commit");
    }
    void SyncStreamQueue()
    {
        BindStreamSection(
            sa::addr::hoodlum ? 0x156CD9D : 0x40647D,
            "\x8b\x46\x04\x85\xc0\x74\x10\xc6\x46\x0d\x01\x8b\x56\x14\x6a\xff\x52\xff\x15\x88\x80\x85\x00",
            uintptr_t(&WaitForRead));
        BindStreamSection(
            0x406669,
            "\x89\x5e\x04\x38\x5e\x0d\x74\x0d\x8b\x4e\x14\x53\x6a\x01\x51\xff\x15\x8c\x80\x85\x00\x88\x5e\x0e",
            uintptr_t(&FinishRead));
        LogLine("CDSTREAM synchronized completion installed");
    }

    // The US Compact loader passes "CdStream" to CreateSemaphoreA. Two processes
    // can then consume each other's wakeups despite having unrelated read queues.
    // Change only this process's name argument to NULL, before the worker starts.
    void PrivateStreamQueue()
    {
        if (!Matches(0x406945, "\x68\xd4\x8a\x85\x00") || !Matches(0x858ad4, "CdStream\0") ||
            !Matches(0x406974, "\xff\xd3\x85\xc0\xa3\x04\x40\x8e\x00") || *reinterpret_cast<HANDLE*>(0x8e4004))
            Stop("unexpected CdStream initializer");
        auto arg = reinterpret_cast<void*>(0x406946);
        DWORD old, unused;
        if (!VirtualProtect(arg, 4, PAGE_EXECUTE_READWRITE, &old))
            Stop("CdStream argument protection");
        memset(arg, 0, 4);
        if (!VirtualProtect(arg, 4, old, &unused) || !FlushInstructionCache(GetCurrentProcess(), arg, 4) ||
            !Matches(0x406945, "\x68\0\0\0\0"))
            Stop("CdStream name argument");
        LogLine("CDSTREAM private queue installed name=NULL");
    }
    void VerifyStreamQueue()
    {
        auto h = *reinterpret_cast<HANDLE*>(0x8e4004);
        DWORD flags{};
        if (!h || !GetHandleInformation(h, &flags) || (flags & HANDLE_FLAG_INHERIT))
            Stop("CdStream handle missing or inherited");
        // Diagnostic only. Inspect our own queue without opening any named object.
        using Query = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
        auto query = reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryObject"));
        alignas(8) BYTE buf[1024]{};
        ULONG used = 0;
        if (query && query(h, 1, buf, sizeof(buf), &used) >= 0 && used >= sizeof(USHORT))
        {
            USHORT bytes;
            memcpy(&bytes, buf, sizeof(bytes));
            LogLine("CDSTREAM verified objectNameBytes=%u inheritable=0", unsigned(bytes));
            if (bytes)
                Stop("shared CdStream queue");
        }
        else
            LogLine("CDSTREAM non-inheritable handle, object name query unavailable");
    }

} // namespace stories::host
