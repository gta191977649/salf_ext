#pragma once
#include "Scripts/Script.h"
#include <deque>
#include <optional>
#include <compare>

namespace stories
{
    class CWorld;
}
namespace stories::debug
{

    class CScriptDebugger
    {
    public:
        enum class eRun
        {
            Live,
            Pause,
            Held,
            Step,
            Over,
            Out,
            Frame
        };
        struct tSite
        {
            uint64_t id = 0, thread = 0, time = 0;
            u32 pc = 0, op = 0;
        };
        struct tSlot
        {
            uint64_t thread = 0, frame = 0;
            int index = -1;
            auto operator<=>(const tSlot&) const = default;
        };
        struct tArg
        {
            tSlot slot;
            int type = 0;
            scm::SCRIPT_VAR before, after;
            bool written = false;
            uint64_t entity = 0;
            tSite origin;
        };
        struct tEvent
        {
            tSite site;
            std::string name;
            int mission = -1, raw = -1, logic = 0;
            u32 next = 0, target = 0;
            bool subjectExists = false;
            bool neg = false, condition = false, branch = false, taken = false, wait = false;
            scm::eOpcodeStatus status = scm::eOpcodeStatus::VM;
            scm::eScriptSeverity severity = scm::eScriptSeverity::None;
            std::vector<tArg> args;
            std::vector<std::string> sa;
            std::vector<uint64_t> entities;
        };
        struct tLife
        {
            std::string kind;
            int handle = -1;
            tSite first, last;
            std::string state;
            bool created = false;
            std::vector<std::pair<tSite, std::string>> changes;
        };
        void Attach(CWorld& world);
        void Start(scm::CTheScripts& scripts, const fs::path& directory);
        std::function<void()> m_OnOpen, m_OnHold;
        const char* m_Title = "";
        std::string m_TracePath;
        void Before(scm::CRunningScript& t, const scm::tScriptCommand& d);
        void After(const scm::CRunningScript& t, const scm::tScriptCommand& d, scm::eOpcodeStatus status);
        void EndFrame();
        void Resume(eRun mode);
        void Draw();
        void Record(bool on);
        void Select(uint64_t id);
        void Select(const tEvent& event);
        void Open();
        void Created(int handle);
        void InspectEntities();
        eRun m_Run = eRun::Live;
        uint64_t m_nSequence = 0, m_nFrame = 0;
        std::set<u32> m_Breakpoints;
        std::function<void()> m_OnPausedDraw;
        std::deque<tEvent> m_History;
        std::optional<tEvent> m_Pending, m_Selected;
        uint64_t m_nThread = 0;
        std::string m_Reason;
        unsigned m_nDraws = 0;
        bool m_bRecording = false;

    private:
        struct tWriter
        {
            tSite site;
            uint64_t entity = 0;
        };
        scm::CTheScripts* m_pScripts = nullptr;
        fs::path m_Directory;
        std::map<u32, std::string> m_Names;
        uint64_t m_nNextThread = 0, m_nStepThread = 0, m_nFrameGoal = 0, m_nSelectedLife = 0;
        int m_nStepDepth = 0;
        bool m_bExecuting = false, m_bFollow = true, m_bPinned = false, m_bFold = true;
        bool m_bShowPending = false;
        int m_nDepth = 0;
        std::map<tSlot, tWriter> m_Writers;
        std::set<tSlot> m_Watches;
        std::map<uint64_t, tLife> m_Lives;
        std::map<std::pair<int, int>, uint64_t> m_Handles;
        std::map<uint64_t, std::pair<tSite, int>> m_Created;
        uint64_t m_nNextLife = 0;
        std::vector<std::pair<scm::SCRIPT_VAR*, tArg>> m_Returns;
        std::ofstream m_File;
        std::string m_Notice;
        char m_Address[16]{};
        void Hold(const char* reason, uint64_t thread);
        void Track(int kind, int handle, uint64_t owner, bool registered);
        void Write(const tEvent& event);
        void Details(const tEvent& event);
        void Controls();
        void Life(uint64_t id);
        const char* Name(u32 op) const;
        const scm::CRunningScript* Thread(uint64_t id) const;
        static uint64_t Frame(const scm::CRunningScript& thread);
    };
} // namespace stories::debug
