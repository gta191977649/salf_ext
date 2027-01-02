#pragma once
#include "World/World.h"
#include "Platform/SA/Callbacks.h"
#include <backends/imgui_impl_dx9.h>
#include "Debug/Console.h"
#include "Debug/ScriptDebugger.h"
#include "Debug/DebugFeed.h"
#include "Debug/FrameCounter.h"
#include "Debug/Trainer.h"
#include <tuple>
namespace stories::debug
{
    class CDebugMenu
    {
    public:
        static constexpr const char* tag[] = {"VM", "HOST", "MISSING", "UNKNOWN", "FAULT"};
        struct Row
        {
            std::string thread, first;
            u32 pc = 0;
            int mission = 0;
            uint64_t hits = 0, seen = 0;
            bool neg = false;
        };
        using Key = std::tuple<u32, scm::eOpcodeStatus, scm::eScriptSeverity>;
        std::map<Key, Row> m_Rows;
        CDebugFeed m_Feed;
        static void DrawFrame(IDirect3DDevice9* device, CDebugMenu* session);
        static bool Enabled();
        static void SetEnabled(bool enabled, CDebugMenu* session);
        static bool FeedEnabled();
        ~CDebugMenu();
        uint64_t m_nLastUiMs = 0;
        using Site = std::tuple<u32, scm::eOpcodeStatus, scm::eScriptSeverity, u32, std::string>;
        std::map<Site, uint64_t> m_Pending;
        void QueueOpcode(const scm::CRunningScript& t, const scm::tScriptCommand& d, scm::eOpcodeStatus status,
                         scm::eScriptSeverity severity);
        bool m_bQuick = false, m_bIgnoreT = false, m_bFeed = false, m_bFitConsole = true;
        bool m_bSubmit = false, m_bCancel = false, m_bFocusQuick = false;
        int m_nWatchOp = -1, m_nWatchStatus = -1;
        void FlushFeed(uint64_t now);
        void DrawFeed(float width, float height, uint64_t now);
        void CloseQuick();
        void Watch(int code, int status);
        std::map<u32, std::string> m_Names, m_Aliases;
        std::map<std::string, u32> m_Commands;
        int Lookup(std::string query) const;
        unsigned m_aCounts[5]{};
        bool m_bConsole = false, m_bReady = false;

        uint64_t m_nSteps = 0;
        std::string m_Error, m_Assertion;
        bool m_bPopupShown = false, m_bExitRequested = false;
        [[noreturn]] void InspectFailure();
        void InspectStop();
        void InspectLoop(bool fatal);
        CScriptDebugger m_Debugger;
        bool m_bShowDebugger = false;
        fs::path m_Out;
        ImGuiContext* m_pCtx = nullptr;
        const char* m_Title = "";
        void Initialise(const scm::CScriptImage& image, std::ostream& logger, const fs::path& build,
                        const fs::path& overrides);
        void Record(const scm::CRunningScript& t, const scm::tScriptCommand& d, scm::eOpcodeStatus status, scm::eScriptSeverity severity);
        void Dump(bool manual = false);
        std::unique_ptr<CDebugConsole> m_Ui;
        CWorld* m_pWorld = nullptr;
        std::ostream* m_pLogger = nullptr;
        bool m_bFrozen = false, m_bLockText = false, m_bSkipRequested = false;
        int m_nSelectRadio = -1;
        CTrainer m_Trainer;
        bool ProcessInput();
        void Update(unsigned dt);
        std::string m_TextBox;
        void Notify(const std::string& text);
        void Reply(const std::string& text, eFeedTone tone = eFeedTone::Text);
        std::string m_Inspection;
        int m_nInspectionHandle = -1;
        void ProcessInspection();
        void ProcessKillEnemies();
        int m_nOnlyOp = -1, m_nOnlyStatus = -1;
        bool m_bShowOpcodes = false, m_bSelectTab = false;
        ImGuiTextFilter m_Search;
        std::map<Key, Row> m_PausedRows;
        uint64_t m_nPausedSteps = 0;
        unsigned m_aPausedCounts[5]{};
        Key m_Selected = {~0u, scm::eOpcodeStatus::VM, scm::eScriptSeverity::None};
        void Freeze(bool on);
        void SwitchTab(bool opcodes);
        unsigned m_nVisibleRows = 0;
        uint64_t m_nRenderedSteps = 0;
        void Table();
        template <typename... A> void Say(const char* fmt, A... args)
        {
            char buf[480];
            if constexpr (sizeof...(A))
            {
                snprintf(buf, sizeof(buf), fmt, args...);
                fmt = buf;
            }
            if (m_pLogger)
                *m_pLogger << "CONSOLE " << fmt << "\n" << std::flush;
            if (m_Ui)
                m_Ui->Line(csys::INFO, fmt);
        }
        void Stats();
        void List(int status, int code = -1, scm::eScriptSeverity severity = scm::eScriptSeverity::None);
        void Commands();
        CVector m_PlayerPos{};
        bool m_bHasPosition = false;
        struct Input
        {
            unsigned key;
            bool down, character;
        };
        std::vector<Input> m_Events;
        float m_fMx = 220, m_fMy = 150, m_fScroll = 0;
        ImVec2 m_Viewport{};
        float m_fUiScale = 0.f;
        bool UpdateScale(IDirect3DDevice9* device, const ImVec2& viewport);
        struct tFeedTarget
        {
            ImVec2 min, max;
            std::shared_ptr<const CScriptDebugger::tEvent> event;
        };
        std::vector<tFeedTarget> m_FeedTargets;
        bool m_bLmb = false, m_bRmb = false;
        void Mouse();
        void Inputs(ImGuiIO& io);
        bool ProcessKey(unsigned k);
        void Draw(IDirect3DDevice9* dev);
    };
} // namespace stories::debug
