#pragma once
#include "Core/FileMgr.h"
#include "Platform/SA/Callbacks.h"
#include "Installer/Overrides.h"
#include <commctrl.h>
#include <mutex>
#include <thread>
namespace stories::host
{
#define TEST_ROOT VCS_LAB_ROOT
    extern bool selected, scrOpened, worldOpened, booted, pendingWorldRestart;
    extern install::Overrides activeMods;
    extern BYTE& packId;
    inline constexpr BYTE vcsPack = 4;
    void LogLine(const char*, ...);
    void* LoadDictionary(const fs::path& path);
    bool CheckModel(Bytes& dff, Bytes& txd);
    [[noreturn]] void Stop(const char*);
    bool RegularDirectory(const char*);
    bool DirectsTo(uintptr_t, uintptr_t);
    uintptr_t OriginalCall(uintptr_t, uintptr_t);
    void Branch(uintptr_t, uintptr_t, BYTE);
    void PrivateStreamQueue();
    void SyncStreamQueue();
    void VerifyStreamQueue();
    void MountPack();
    bool RequestVcsWorld();
    void LeaveVcsWorld();
    void InstallPostEffects();
    void InstallEntityLights();
    void Attach(HMODULE);
    template <size_t N> bool Matches(uintptr_t addr, const char (&bytes)[N])
    {
        return std::memcmp(reinterpret_cast<const void*>(addr), bytes, N - 1) == 0;
    }

} // namespace stories::host
