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
    inline constexpr BYTE lcsPack = 5;
    extern bool lcsSelected;
    void LogLine(const char*, ...);
    void* ReadStream(Bytes& data, int type, uintptr_t reader);
    void* LoadDictionary(const fs::path& path);
    bool CheckModel(Bytes& dff, Bytes& txd);
    bool SupportsExtendedModels();
    unsigned FirstPathModel();
    void WriteCode(uintptr_t site, const BYTE* code, size_t length);
    u8* ModelInfo(int saModel);
    bool HasCollisionModel(int saModel);
    [[noreturn]] void Stop(const char*);
    bool RegularDirectory(const char*);
    bool DirectsTo(uintptr_t, uintptr_t);
    uintptr_t OriginalCall(uintptr_t, uintptr_t);
    void Branch(uintptr_t, uintptr_t, BYTE);
    void ReplaceWithCall(uintptr_t site, uintptr_t target, size_t length);
    void PrivateStreamQueue();
    void SyncStreamQueue();
    void VerifyStreamQueue();
    void MountPack();
    bool RequestStoryWorld();
    void LeaveVcsWorld();
    enum class eSessionEnd
    {
        Restart,
        Switch,
        Exit
    };
    void EndStorySession(eSessionEnd reason);
    void InstallPostEffects();
    void InstallEntityLights();
    void Attach(HMODULE);
    template <size_t N> bool Matches(uintptr_t addr, const char (&bytes)[N])
    {
        return std::memcmp(reinterpret_cast<const void*>(addr), bytes, N - 1) == 0;
    }

} // namespace stories::host
