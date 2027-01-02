#pragma once
#include "Platform/SA/Host.h"
#include "Core/GameResources.h"
#include "Scripts/ScriptImage.h"
#include "Renderer/TimeCycle.h"
#include "Frontend/StoriesMessageScreen.h"
#include <atomic>
#include <memory>
namespace stories::host::setup
{
    enum eLoadingPhase
    {
        Idle,
        Working,
        Complete,
        Error,
        Cancelled,
        Results,
        Checking,
        Prompt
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
        void DiscardCandidate();
        void Shutdown();
        void Backdrop(IDirect3DDevice9* dev, float w, float h);
        std::string m_Label;
        int m_nPercent = 0;
        std::thread m_aThread;
        install::Overrides m_NextMods;
        bool m_bHeld = false, m_bNeedsConsent = false;
        eStory m_Story = eStory::VCS;
        std::unique_ptr<scm::CScriptImage> m_Image;
        std::vector<std::string> m_Lines;
        std::string m_Result;
        bool m_bOpcodes = false, m_bF10 = false;
        bool m_bDiagnostic = false, m_bAudit = false;
        void RunLcsStartup();
        fs::path m_Root;
        fs::path m_Source;
        CStoriesMessageScreen m_Message;
        bool m_bAcknowledged = false;
        bool m_bRepair = false;
        bool ProcessMessage();
        bool Preflight();
        void Continue(bool checked);
        std::unique_ptr<CGameResources> m_Candidate;
        void Update(std::string message, int value);
        void Begin(eStory story = eStory::VCS, bool consent = false);
        void WatchInstallation();
        static void InstallSplashDraw();
        void ReleaseSplashes();
        void* SplashTexture(unsigned slot);

    private:
        using ChangeHandle = std::unique_ptr<void, decltype(&FindCloseChangeNotification)>;
        ChangeHandle m_Changes{nullptr, FindCloseChangeNotification};
        fs::path m_VerifiedRoot;
        bool CanReuseInstallation();
        void Install(bool consent);
        void PrepareLcs(bool story);
        void PrepareResources(const install::Folders& choices, bool consent);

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

} // namespace stories::host::setup
