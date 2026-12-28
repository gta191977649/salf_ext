#pragma once
#include "Platform/SA/Host.h"
#include "Renderer/TimeCycle.h"
#include <atomic>
namespace vcs::host::setup
{
    enum eLoadingPhase
    {
        Idle,
        Working,
        Complete,
        Error,
        Cancelled
    };
    class CLoadingScreen
    {
    public:
        std::atomic<eLoadingPhase> m_Phase{Idle};
        std::atomic<bool> m_Cancel{false};
        std::mutex m_Lock;
        Bytes m_Pixels;
        IDirect3DTexture9* m_pTexture = nullptr;
        void Release();
        void Backdrop(IDirect3DDevice9* dev, float w, float h);
        std::string m_Label;
        int m_nPercent = 0;
        std::thread m_aThread;
        install::Overrides m_NextMods;
        bool m_bHeld = false, m_bNeedsConsent = false;
        fs::path m_Root = TEST_ROOT "\\update\\gtavcs";
        void Update(std::string message, int value);
        void Begin(bool consent = false);
        static void InstallSplashDraw();
        void ReleaseSplashes();
        void* SplashTexture(unsigned slot);

    private:
        struct tSplash
        {
            void* dictionary = nullptr;
            void* texture = nullptr;
            bool tried = false;
        };
        std::array<tSplash, 7> m_Splashes{};
        unsigned m_nFirstSplash = 0;
    };
    CLoadingScreen& GetLoadingScreen();

} // namespace vcs::host::setup
