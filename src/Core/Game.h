#pragma once
#include "Debug/DebugMenu.h"
#include "Debug/DebugLog.h"
#include "Renderer/PostEffects.h"
#include "Renderer/Coronas.h"
#include "Renderer/Clouds.h"
#include "Platform/SA/WaterRender.h"
#include "SaveGame/GenericGameStorage.h"
#include "World/World.h"
#include <array>
#include <optional>
namespace stories
{
    extern bool swimTest;
    extern short testForkAxis, testReverse;
    class CGame
    {
    public:
        explicit CGame(eStory story = eStory::VCS, const fs::path& report = {});
        const tStoryProfile& m_Profile;
        enum class eSessionType : u8
        {
            SinglePlayer,
            Multiplayer
        };
        eSessionType m_SessionType = eSessionType::SinglePlayer;
        bool m_bDeveloper = false;
        struct tClockWarning
        {
            int hour = 0, minute = 0, warningMinutes = 0;
            u32 flashTimer = 0;
        };
        tClockWarning m_ClockWarning;
        void LogBuild(const fs::path& script);
        void InitialiseSky();
        scm::CScriptImage m_Image;
        debug::CDebugMenu m_View;
        CPostEffects m_PostEffects;
        host::CWaterRender m_WaterRender;
        CClouds m_Clouds;
        tSunIntensity m_SunIntensity{};
        int m_nSunSeed = 1;
        u8 m_nSunJitter = 0;
        void* m_pSunRaster = nullptr; // Borrowed from the session's particle dictionary.
        bool m_bPostEffectsDrawn = false, m_bPostEffectsFailed = false;
        bool m_bNativeColourDrawn = false;
        bool m_bSmoke = false, m_bSkipAll = false, m_bSkipOnce = false;
        unsigned m_nSmokePhase = 0, m_nSmokeFrame = 0;
        uint64_t m_nSmokeNext = 0;
        uint64_t m_nPhaseAt = 0;
        void ProcessKey(unsigned k);
        // All input stays inside this sandbox's window subclass.
        // Never drive foreground focus or global keyboard state.
        bool m_bTestConsole = false, m_bRequestedSkip = false;
        void ConsoleTest();
        void TestFlightInput();
        void DebuggerTest();
        bool m_bTestDebugger = false;
        unsigned m_nFeedTest = 0;
        uint64_t m_nFeedEvent = 0, m_nFeedClock = 0;
        struct tConsolePed
        {
            int ped = -1, blip = -1;
        };
        std::array<tConsolePed, 4> m_aConsolePeds{};
        void TestEnemyCommand(unsigned frame);
        bool m_bTestPager = false;
        void PagerTest();

        // Runs only inside the isolated MPACK. Drive the actual actor/vehicle and let SCM decide success.
        bool m_bTestMission = false;
        bool m_bFailureBlast = false;
        int m_nFailureWeapon = -1;
        uint64_t m_nFailureStandingSince = 0;
        bool m_bTestGod = false;
        unsigned m_nTestHitsBlocked = 0;
        int m_nTestHelpState = 0;
        std::optional<CVector> m_Contact;
        std::map<int, CVector> m_TestContacts;
        uint64_t m_nNextContact = 0;
        int m_nCutsceneSkips = 0;
        unsigned m_nTestSkipFrame = 180;
        int m_nTestVehicle = -1;
        bool m_bEnterTestVehicle = false;
        bool m_bTestHose = false, m_bTestAirFire = false;
        int m_nAirTarget = -1;
        uint64_t m_nNextAirReport = 0;
        void TestAircraftGuns(uint64_t now);
        std::optional<CVector> m_TestHover;
        float m_fHoverSpeed = 25.f;
        CVector m_HoverVelocity{};
        int m_nHoverRef = -1;
        bool m_bHoverCar = false;
        void TestHover();
        bool m_bTestCombat = true, m_bTestHiddenTargets = false, m_bTestRiders = false;
        std::optional<CVector> m_TestGuard;
        float m_fTestGuardRange = 0.f;
        bool m_bTestMarkers = true;
        int m_nTestOpponent = -1;
        uint64_t m_nNextHoseReport = 0;
        uint64_t m_nNextTravel = 0;
        std::map<int, int> m_TestTargets;
        std::set<int> m_HiddenTestBlips;
        std::map<int, CVector> m_TestAmmoPickups;
        uint64_t m_nNextAction = 0, m_nNextSkip = 0;
        uint64_t m_nPassengerShot = 0;
        std::map<int, int> m_TestFriends;
        uint64_t m_nNextProbe = 0;
        std::array<uint64_t, 20> m_TestButtonsUntil{};
        void ApplyCampaignPad();
        bool m_bObserveShots = false, m_bSkipMotionCapture = false;
        std::optional<CVector> m_TestCheckpoint;
        uint64_t m_nShotCaptureAt = 0;
        int m_nShotEntity = -1;
        bool m_bShotVehicle = false;
        unsigned m_nShotCaptures = 0;
        std::map<int, std::string> m_TestGestures;
        int m_nTestPursuit = -1;
        int m_nLastTarget = -1, m_nLastTargetHealth = -1;
        bool m_bFollowBehind = false;
        float m_fFollowDistance = 16.f, m_fFollowHeight = 0.f;
        void CampaignInput(uint64_t now);
        void CampaignCheckpoint();
        bool m_bHoldContacts = false, m_bPreviewMission = false;
        bool TestCombat(uint64_t now);
        static bool FindFiringPosition(CVector target, CVector offset, CVector& point, bool level, bool seated);
        std::vector<std::string> m_SceneQueue;
        size_t m_nScene = 0;
        unsigned m_nMissingAnimations = 0;
        void PrepareSceneTest();
        void SceneTest();
        int m_nPhase = -1;
        uint64_t m_nEntered = 0, m_nReportAt = 0;
        std::set<unsigned> m_Captures;
        std::ofstream m_Missing;
        std::set<u32> m_UnboundSites;
        void AuditMission(const scm::CRunningScript& t, const scm::tScriptCommand& d, scm::eOpcodeStatus status);
        void MissionTest();
        bool m_bTestLiberty = false, m_bTestLibertyCamera = false;
        uint64_t m_nNextLibertyInput = 0;
        void CampaignInputLiberty();
        void TestLiberty(const scm::CRunningScript& thread, const scm::tScriptCommand& command);
        // The isolated driving probe can opt into assisted travel. SCM owns all objectives.
        struct tPadTest
        {
            bool enabled = false, approach = false, failure = false, failed = false, immersed = false;
            bool restoreMouseAim = false, dropped = false;
            unsigned passes = 0, limit = 1;
            int immersedEntity = -1;
            int car = -1, blip = -1, pickup = -1;
            int colourCheck = -1;
            int streetSeats = 0, seats = 0, parked = -1, passengers = -1;
            bool wantedCheck = false, avoidPolice = false;
            uint64_t startDriving = 0, checkRide = 0, nextSeatCheck = 0;
            std::optional<CVector> bay;
            uint64_t shopOwner = 0, confirmPoll = 0, cancelPoll = 0, nextPress = 0, pressUntil = 0;
            uint64_t nextRequest = 0;
            int button = -1, secondButton = -1, protectedRemote = -1;
            bool bought = false, engage = false;
            bool guard = false, melee = false, hold = false, inspect = false;
            bool snipe = false;
            float tailDistance = 0.f;
            float driveHeading = 0.f;
            int driveDuration = 0;
            bool rolling = false;
            int exitVehicle = -1;
            float exitDistance = 0.f;
            CVector driveOrigin{};
            uint64_t nextTail = 0, photoStart = 0;
            bool photograph = false;
            int opponent = -1, health = -1;
            uint64_t nextFlank = 0;
            std::optional<CVector> waypoint, lastContact;
            uint64_t nextContact = 0, travelAfter = 0;
            uint64_t owner = 0, nextAction = 0, nextSample = 0, nextSkip = 0, lastMove = 0, reverseUntil = 0;
            std::optional<CVector> destination, stagedGoal, checkpoint;
            std::map<int, int> markedPeds, markedCars;
            float radius = 0.f;
            uint64_t settleUntil = 0;
            std::map<int, CVector> contacts;
            CVector lastPosition{}, routeGoal{};
            std::vector<CVector> route;
            bool onFoot = false, inCar = false;
            short steer = 0, forward = 0, gas = 0, brake = 0, enter = 0;
            short target = 0, attack = 0;
        } m_PadTest;
        void ObservePadTest(const scm::CRunningScript& thread, const scm::tScriptCommand& command);
        static int FindEscortVehicle(CWorld& world, CVector origin, int required);
        void UpdatePadTest();
        void ReadPadRequest(uint64_t now);
        bool ApproachPadGoal(int car, CVector at, CVector goal, float radius);
        void ApplyPadTest();

        // Test-only. Keep the VM parked at the first controllable frame during the sweep.
        // Place the player on each trigger, then run the ordinary gate and collision code.
        bool m_bTestWorld = false, m_bWorldStarted = false, m_bWorldDone = false;
        size_t m_nDoorIndex = 0;
        unsigned m_nDoorStep = 0, m_nDoorDue = 0, m_nDoorSuccess = 0;
        int m_nMaxEntities = 0, m_nMaxLods = 0, m_nMaxSuper = 0;
        bool m_bCrossed = false, m_bMarkerSeen = false;
        int m_nDepthCar = 0;
        bool m_bCarChecked = false;
        // Invoke the same opcode adapters with isolated output cells, without
        // adding an instruction to MAIN.SCM or writing to its globals.
        CVector ReadProbePosition(int id, bool vehicle);
        void PrepareDepthCar(CVector at);
        void SampleRender();
        void WorldTest(unsigned ms);
        void IdeTest(unsigned ms);
        void JetSkiTest(unsigned ms);
        std::array<int, 4> m_TestFleet{};
        CVector m_RideStart{};
        void PedTest(unsigned ms);
        int m_nProbeActor = -1;
        unsigned m_nPedIndex = 0, m_nPedStart = 0, m_nPedSample = 0;
        std::array<int, 24> m_aCrowdTestPeds{};
        void TestCrowd(unsigned ms, int model);

        // Storage methods, called on the game thread only.
        std::optional<save::CPedSaveStructure> m_Resumed;
        bool m_bRestored = false;
        unsigned m_nResumedAt = 0;
        save::CPedSaveStructure CapturePlayer();
        void ProcessStorage();
        void RestorePlayer(unsigned ms);
        unsigned m_nSaveProbeAt = 0;
        void SaveProbe(unsigned ms);

        void SmokeTest();
        bool m_bTrafficTest = false;
        unsigned m_nTrafficSample = 0;
        void TrafficTest(unsigned ms);
        void TransitTest(unsigned ms);
        unsigned m_nTransitStep = 0, m_nTransitDue = 0, m_nTransitLimit = 0;
        int m_nTransitVehicle = 0;
        CVector m_TransitParking{};
        bool m_bTransitWalked = false;
        void Input();
        std::ofstream m_LogFile;
        debug::CDebugLog::CBuffer m_LogBuffer{m_LogFile.rdbuf()};
        std::ostream m_Output{&m_LogBuffer};
        std::unique_ptr<scm::CTheScripts> m_pScripts;
        std::unique_ptr<CWorld> m_pWorld;
        void InitialiseWorld(scm::eScriptMode mode);
        bool ProcessSessionCommand(scm::CRunningScript& thread, const scm::tScriptCommand& command);
        void StartLcs(scm::CScriptImage&& image, unsigned ms);
        unsigned m_nPrevious = 0, m_nConvoyFrame = 0;
        unsigned m_nClimateStart = 0, m_nClimateStep = 0;
        void ClimateProbe(unsigned ms);
        int m_nSavedHour = 0, m_nSavedMinute = 0;
        int m_nSample = 0;
        bool m_bStopped = false;
        bool m_bCheckedClock = false;
        int m_nOfficeAt = -1;
        unsigned m_nControlFrames = 0;
        int m_nPreviousX = 0, m_nPreviousY = 0;
        void Process(unsigned ms);
        void Halt(const std::exception& error);
        bool m_bCutsceneUpdated = false;
        void UpdateCutscene();
    };

    std::unique_ptr<CGame>& Current();
} // namespace stories
