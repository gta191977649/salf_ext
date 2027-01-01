#pragma once
#include "Scripts/ScriptImage.h"
#include "Scripts/ScriptOpcodePolicy.h"
namespace stories::scm
{
    struct SCRIPT_VAR
    {
        u32 bits = 0;
        std::string str;
        SCRIPT_VAR() = default;
        SCRIPT_VAR(i32 x);
        static SCRIPT_VAR FromFloat(float x);
        i32 AsInt() const;
        float AsFloat() const;
    };
    struct tScriptParam
    {
        SCRIPT_VAR val;
        SCRIPT_VAR* ptr = nullptr;
        int type = 0;
        int index = -1;
        mutable bool written = false;
        int AsInt() const;
        float AsFloat() const;
        void Set(SCRIPT_VAR v) const;
    };
    struct tScriptCommand
    {
        u32 pc = 0, next = 0, op = 0;
        bool neg = false;
        int in = 0, out = 0, advance = 0;
        std::vector<tScriptParam> args;
        eOperation operation = eOperation::Unknown;
    };
    struct tScriptFrame
    {
        u32 ret;
        int base;
        std::vector<SCRIPT_VAR*> outs;
        int inputCount = 0;
        bool neg = false, call = false;
        uint64_t debugId = 0;
    };
    class CRunningScript
    {
    public:
        // Shared by nested workers of one mission, independent of the code segment.
        uint64_t m_nOwnerId = 0;
        uint64_t m_nDebugId = 0;
        int m_nRawCondition = -1;
        bool m_bMissionScoped = false;
        bool m_bResidentWorker = false, m_bSuspended = false;
        bool m_bRequiredForProgress = false;
        bool m_bTraceMissionBranch = false;
        u32 m_nCurrentIP = 0;
        int m_nMissionId = -1;
        std::string m_Name = "MAIN";
        std::array<SCRIPT_VAR, 106> m_aLocalVars{};
        std::vector<tScriptFrame> m_Stack;
        int m_nBase = 0;
        bool m_bCondition = false, m_bFinished = false;
        bool m_bDeathArrestEnabled = true, m_bDeathArrestExecuted = false;
        int m_nLogic = 0;
        bool m_bSkipWakeTime = false;
        uint64_t m_nWake = 0;
        void UpdateCompareFlag(bool value, bool neg = false);
    };
    class CScriptVM
    {
    public:
        const CScriptImage& m_Image;
        std::array<SCRIPT_VAR, 6400> m_aScriptSpace{};
        SCRIPT_VAR m_Invalid;
        uint64_t m_nClock = 0, m_nSteps = 0, m_nNextOwnerId = 1;
        float m_fTimeStep = 0.f;
        float GetScriptFrameStep() const;
        static constexpr unsigned FramesPerSecond = 30;
        static constexpr bool IsFrameBrief(unsigned ms)
        {
            return ms && ms < (1000u + FramesPerSecond - 1) / FramesPerSecond;
        }
        unsigned AdvanceClock(unsigned elapsed);
        std::vector<std::unique_ptr<CRunningScript>> m_Active;
        std::function<void(CRunningScript&, const tScriptCommand&)> m_Before;
        std::function<bool(CRunningScript&, const tScriptCommand&)> m_Engine;
        explicit CScriptVM(const CScriptImage& im);
        CRunningScript& StartNewScript(u32 ip, int mission = -1);
        SCRIPT_VAR& GetLocal(CRunningScript& t, int n);
        tScriptParam ReadParameter(CRunningScript& t, u32& pc);
        tScriptCommand ReadCommand(CRunningScript& t);
        u32 GetBranchTarget(const CRunningScript& t, int label) const;
        void ReturnFromCall(CRunningScript& t);
        bool InterruptForDeathArrest(CRunningScript& thread, SCRIPT_VAR& missionFlag);
        enum Run
        {
            Continue,
            Yield,
            Done
        };
        Run ProcessNextCommand(CRunningScript& t);
        Run ProcessOneCommand(CRunningScript& t, const tScriptCommand& d);
    };
    std::string Describe(const CRunningScript& t, const tScriptCommand& d);
    enum class eOpcodeStatus
    {
        VM,
        Host,
        Missing,
        Unknown,
        Fault
    };
    enum class eScriptMode
    {
        Gameplay,
        Strict,
        Exploration
    };

    class CTheScripts
    {
    public:
        eOpcodeStatus m_Status = eOpcodeStatus::VM;
        eScriptSeverity m_Severity = eScriptSeverity::None;
        std::function<void(CRunningScript&, const tScriptCommand&)> m_BeforeTrace;
        std::function<void(const CRunningScript&, const tScriptCommand&, eOpcodeStatus)> m_Observe;
        CScriptVM m_VM;
        std::ostream& m_Log;
        const eScriptMode m_Mode;
        bool m_bStrictOverride = false;
        bool IsGameplay() const { return m_Mode == eScriptMode::Gameplay && !m_bStrictOverride; }
        std::set<std::pair<u32, u32>> m_Reported;
        std::string m_RejectReason;
        bool m_bFull = false;
        std::function<void()> m_BeginFrame;
        std::function<bool()> m_CanSuspendWorker;
        std::map<u32, size_t> m_Unsupported;
        std::set<u32> m_Visited;
        std::string m_Last, m_Failure;
        struct tTrace
        {
            u32 pc;
            int mission;
            uint16_t opcode;
            eOpcodeStatus status;
            eScriptSeverity severity;
        };
        std::array<tTrace, 32> m_Recent{};
        unsigned m_nTrace = 0;
        void Trace(const CRunningScript& thread, const tScriptCommand& command);
        int m_nPlayerRequests = 0;
        std::map<int, int> m_MissionRequests;
        int GetMissionRequests(int id) const;
        bool m_bEnded = false;
        std::function<bool(CRunningScript&, const tScriptCommand&)> m_Dispatch;
        CTheScripts(const CScriptImage& im, std::ostream& out, eScriptMode mode);
        void Process(unsigned delta);
        // True only when the script scheduler consumed a frame.
        bool ProcessFrame(unsigned elapsed);
        void PrintReport();

    private:
        void RunThreads(unsigned delta);
    };
} // namespace stories::scm
