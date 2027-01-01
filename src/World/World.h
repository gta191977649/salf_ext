#pragma once
#include "Platform/SA/Addresses.h"
#include "Scripts/ScriptResources.h"
#include "Scripts/ScriptMarkers.h"

#include "Scripts/Script.h"
#include "Platform/SA/ScriptEngine.h"
#include "Platform/SA/PlayerRules.h"
#include "Renderer/Weather.h"
#include "Renderer/UserDisplay.h"
#include "Renderer/Camera.h"
#include "Renderer/Radar.h"
#include "Renderer/Hud.h"
#include "Renderer/DollarParticle.h"
#include "Entities/Ped.h"
#include "Entities/Vehicle.h"
#include "Entities/Ferry.h"
#include "Entities/Train.h"
#include "Entities/Plane.h"
#include "Entities/Object.h"
#include "Entities/Weapon.h"
#include "Streaming/ModelInfo.h"
#include "Streaming/Streaming.h"
#include "World/EntryExitMgr.h"
#include "World/Garages.h"
#include "World/Rubbish.h"
#include "World/TheZones.h"
#include "World/PathFind.h"
#include "World/Population.h"
#include "World/Building.h"
#include "World/FerrisWheel.h"
#include "World/Winch.h"
#include <optional>
#include "Cutscenes/CutsceneManager.h"
namespace stories
{
    class CWorld
    {
    public:
        sa::CScriptEngine m_ScriptEngine;
        CWeather m_Weather;
        scm::CTheScripts& m_Scripts;
        CPlayerPed m_Player;
        sa::CPlayerRules m_PlayerRules;
        CModelInfo m_ModelInfo;
        void UpdateElementBindings();
        void UpdateStreamedObjects(unsigned dt);
        unsigned m_nPlacementDelay = 0;
        CPed m_Peds;
        CVehicle m_Vehicles;
        CObject m_Objects;
        CGarages m_Garages;
        CRubbish m_Rubbish;
        CDollarParticle m_DollarParticle;
        struct tParticleEmitter
        {
            CVector origin, velocity;
            float size;
            enum class eType : int
            {
                DarkSmoke = 4,
                SmallFire = 10,
                DryIce = 12,
                SmokeTrail = 17,
                RocketTrail = 19
            } type;
            CVector colour;
            uint64_t start, next, end;
        };
        std::vector<tParticleEmitter> m_ParticleEmitters;
        void ProcessParticleEmitters();
        void* m_pDollarRaster = nullptr;
        std::array<void*, 8> m_apCoronaTextures{};
        void* m_pExplosionShadow{}; // Borrowed from the VCS particle dictionary.
        uint64_t m_nDollarOwner = 0;
        uint64_t m_nDisableSplashOwner = 0;
        uint64_t m_nBrakeOwner = 0, m_nHiddenHudOwner = 0;
        CTheZones m_Zones;
        CPathFind m_PathFind;
        CPopulation m_Population;
        CBuilding m_Buildings;
        CFerry m_Ferry;
        CTrain m_Trains;
        CPlane m_Planes;
        CFerrisWheel m_FerrisWheel;
        CWinch m_Winch;
        CCamera m_Camera;
        CRadar m_Radar;
        CHud m_Hud;
        CEntryExitManager m_EntryExitMgr;
        CCutsceneMgr m_CutsceneMgr;
        CAERadioTrackManager m_Radio;
        bool m_bHandedOff = false, m_bControlReady = false;
        const tStoryProfile& Profile() const { return m_Scripts.m_VM.m_Image.Profile(); }
        bool IsVcs() const { return Profile().story == eStory::VCS; }
        bool IsLcs() const { return Profile().story == eStory::LCS; }
        explicit CWorld(scm::CTheScripts& owner);
        ~CWorld();
        void RestoreTimeScale();
        void RestoreSecurityCamera();
        void RestoreSteeringDelay();
        void RestoreRemoteDetonation();
        int m_nRemoteCar = -1, m_nProtectedDriverCar = -1;
        uint64_t m_nRemoteOwner = 0;
        bool m_bPreviousDisableDetonation = false;
        bool m_bPreviousDisableContact = false;
        bool m_bSecurityCamera = false;
        int m_nPreviousCCTV = -1;
        uint64_t m_nCCTVOwner = 0;
        int m_nPreviousSteeringDelay = -1;
        uint64_t m_nSteeringDelayOwner = 0;
        bool ReadRotation(const u8* entity, const scm::tScriptCommand& d);
        float m_fPreviousTimeScale = -1.f;
        uint64_t m_nTimeScaleOwner = 0;
        // SA shares one script model flag across all of our VM threads.
        std::map<int, std::set<uint64_t>> m_MissionModels;
        int ResolveScriptModel(int source);
        void ReleaseMissionModel(int model, uint64_t owner);
        bool IsObjectValid(int id);
        bool IsPedValid(int id);
        bool IsVehicleValid(int id);
        void Process(unsigned dt, bool restored = true);
        bool IsRestartingAfterDeath() const;
        bool IsRestartingAfterArrest() const;
        void CheckDeathArrest();
        // Read the PS2 building swap and ENEX registries for this DLC only.
        struct Room
        {
            int area;
            CVector center;
            float radius;
        };
        std::map<std::pair<u32, int>, Room> m_Rooms;
        std::map<u32, int> m_States;
        int m_nArea = 0;
        std::array<int, 2> m_AllowedCollision{};
        uint64_t m_nAllowedCollisionOwner = 0;
        int m_nVisibilityMode = 0;
        struct Shell
        {
            int area, slot;
            CVector position;
        };
        std::vector<Shell> m_Shells;
        // Script hash -> (active state, generation-checked SA building handle).
        std::map<u32, std::set<std::pair<int, int>>> m_ExteriorSwaps;
        std::map<u8*, u8> m_HiddenShells;
        void RestoreShells();
        void HideStaticCopy(int slot, int area, CVector position);
        void SwapShells(int id, CVector at);
        void LoadWorld();
        // Keep the SCM room for saves, markers and gates even when SA streams the street.
        std::set<int> m_DetachedAreas;
        int m_nSharedArea = 0;
        std::set<CElementStore::tInstance> m_SharedEntities;
        bool CanSeeOutside() const;
        int ApplySceneArea(int id);
        int EntityArea(eElement kind, int handle, int area);
        void RestoreSharedArea();
        void SetVisibleArea(int id);
        void SelectArea(int id, CVector at);
        int GetActiveArea(CVector at) const;
        bool SetSwap(u32 hash, int state);
        // SA's SET_*_COORDINATES helpers can replace a deep position with
        // the highest outdoor surface. Preserve explicit VCS coordinates and the
        // conventional -1000 ground query. No edits to SALF's script handlers.
        CVector ResolveScriptGround(CVector p);
        static bool HasExplicitHeight(CVector p);
        enum class NativeEntity : uintptr_t
        {
            Ped = sa::addr::GetPed,
            Vehicle = sa::addr::GetVehicle,
            Object = sa::addr::GetObjectFromPool
        };
        void PlaceDeep(NativeEntity type, int handle, CVector at, bool useBase = true);
        void PlacePed(int h, CVector at, bool detach = false);
        void PlaceVehicle(int h, CVector at, bool useBase = true);
        struct tTaxiStop
        {
            CVector position;
            float heading;
        };
        std::vector<tTaxiStop> m_TaxiStarts;
        std::optional<tTaxiStop> m_TaxiDestination;
        struct tShortcutTaxi
        {
            enum class eState { Waiting, Departing, Arriving, Leaving };
            int vehicle = -1, driver = -1, blip = -1;
            tTaxiStop destination{};
            eState state = eState::Waiting;
            uint64_t deadline = 0;
        } m_ShortcutTaxi;
        bool m_bTaxiRestartPending = false;
        bool DoesShortcutTaxiExist();
        void ClearShortcutTaxi();
        void StartShortcutTaxi(const CVector& player);
        void ProcessShortcutTaxi();
        struct tClockEvent
        {
            u8 hour, minute;
            uint16_t event;
            bool triggered;
        };
        tClockEvent m_ClockEvent{};
        bool m_bDeveloperFlag = false;
        // CDarkel keeps a borrowed message until the frenzy ends, even
        // across a change of the active GXT table.
        std::optional<std::string> m_FrenzyMessage;
        std::optional<CElementStore::tBinding> m_InterruptedWeapon;
        void UpdateFrenzy(bool leaving);
        int m_nMissionFlag = -1;
        tOnscreenTimer m_OnscreenTimer;
        tCounterColours m_NextCounterColours;
        std::map<int, tCounterStyle> m_Counters;
        tScriptText m_TextStyle;
        std::vector<tScriptText> m_DisplayText;
        int m_nWorldMode = 0;
        // Script global initialized at SLUS 0x254204, not SA's game speed.
        float m_fScriptScale0556 = 1.f;
        uint64_t m_nScriptScaleOwner = 0;
        float m_fWorldTimer = -1.f;
        bool m_bCameraFlag = false;
        bool m_bStopRifleBulletsAtBuildings = false;
        bool m_bSniperTrace = false;
        std::set<int> m_PhotographedPeds;
        uint64_t m_nBulletRuleOwner = 0;
        std::optional<CVector> m_RadarAnchor;
        CVector m_RadarOrigin{};
        bool m_bSavePending = false;
        struct tSaveLocation
        {
            CVector position{};
            bool flag = false;
            int level = 0;
        } m_SaveLocation;
        struct Pickup
        {
            CVector at;
            int area;
        };
        std::map<int, Pickup> m_SavePickups;
        CScriptHandles m_Pickups;
        std::map<int, int> m_DroppedWeapons;
        std::array<int, sa::addr::CollectedPickupCount> m_ObservedPickups{};
        void ObservePickupRewards();
        std::set<int> m_StreetPickups, m_CarGenerators;
        bool m_bSkipPending = false;
        bool m_bPauseDisabled = false;
        bool m_bHudHidden = true, m_bRadarHidden = false, m_bInteriorRadarHidden = false, m_bFreezeClock = false;
        uint64_t m_nWidescreenOwner = 0;
        uint64_t m_nPlayerControlOwner = 0;
        void SetWidescreen(bool enabled, uint64_t owner);
        void UpdateRadar();
        CScriptMarkers m_Markers;
        CScriptHandles m_Fires;
        bool m_bPadWasDown = false, m_bPadRead = false, m_bPadPressed = false;
        void BeginPadFrame();
        void SampleWeaponUse();
        int CurrentWeaponType(int actor);
        bool m_bDetonatorReady = false, m_bDetonatorUsed = false;
        bool AddExplosion(const CVector& position, int type);
        CVector GetPosition(int h, bool vehicle = false);
        int GetRemoteVehicle();
        float Ground(const CVector& p, const char* origin);
        void SkipCutscene();
        void CreatePlayer(const std::vector<scm::tScriptParam>& a);
        bool ProcessScriptCommand(scm::CRunningScript& t, const scm::tScriptCommand& d);
        bool ProcessWorldCommands(scm::CRunningScript& t, const scm::tScriptCommand& d);
        bool ProcessLocateCommands(scm::CRunningScript& t, const scm::tScriptCommand& d);
        bool ProcessExtendedCommands(scm::CRunningScript& t, const scm::tScriptCommand& d);
        bool ProcessMissionCommands(scm::CRunningScript& t, const scm::tScriptCommand& d);
        bool ProcessPedCommands(scm::CRunningScript& t, const scm::tScriptCommand& d);
        bool ProcessVehicleCommands(scm::CRunningScript& t, const scm::tScriptCommand& d);
        bool ProcessObjectCommands(scm::CRunningScript& t, const scm::tScriptCommand& d);
        bool ProcessCameraCommands(scm::CRunningScript& t, const scm::tScriptCommand& d);
        void RenderCraneCables() const;

    private:
        void LoadMapEntities();
        void SetPlayerControl(int enabled, scm::CRunningScript& thread, const scm::tScriptCommand& command);
        bool ProcessOperation(scm::CRunningScript& thread, const scm::tScriptCommand& command);
        int m_nLastRandomPed = -1;
        bool GetRandomCharInArea(scm::CRunningScript& thread, const scm::tScriptCommand& command);
        int m_nJumpsTotal = 0, m_nJumpsFound = 0, m_nHiddenPackages = 0;
        int m_nTotalRampages = 0, m_nTotalExports = 0;
        int m_nPlayerModel = -1;
        std::map<std::string, int> m_OutfitModels;
        scm::SCRIPT_VAR* m_pFortStauntonFlag = nullptr;
        bool IsScriptPlayer(int handle) const;
        bool ProcessPlayerCommand(scm::CRunningScript& thread, const scm::tScriptCommand& command);
        bool ProcessVehicleCommand(scm::CRunningScript& thread, const scm::tScriptCommand& command);
        bool ProcessGeneratorCommand(const scm::tScriptCommand& command);
        bool ProcessPickupCommand(scm::CRunningScript& thread, const scm::tScriptCommand& command);
        int m_nFrozenPedZoom = -1;
        struct tPhone
        {
            int entity;
            CVector position;
            int blip = -1;
        };
        std::vector<tPhone> m_Phones;
        struct tCrusherCrane
        {
            int entity;
            CVector position;
            CVector pickupMin, pickupMax, dropoff;
            float heading = 0.f;
            bool active = false;
            int vehicle = -1, crushed = -1;
            CVector start{};
            unsigned elapsed = 0;
            int boom = -1, lid = -1, magnet = -1;
            unsigned retry = 0, opening = 0;
            float reach = 0.f, height = 0.f, roof = 0.f;
            CVector hook{}, tip{};
            bool visible = false;
        };
        void UpdateCrane(tCrusherCrane& crane, CVector hook, float lidAngle, unsigned dt);
        void ReleaseCrane(tCrusherCrane& crane);
        void ProcessCranes(unsigned dt);
        std::vector<tCrusherCrane> m_Cranes;
        u8 m_nCrusherRewardMultiplier = 1;
        void ActivateCrusher(const scm::tScriptCommand& command);
        size_t m_nAllocatedPhones = 0;
        int GrabPhone(float x, float y);
        bool ProcessObjectCommand(scm::CRunningScript& thread, const scm::tScriptCommand& command);
    };
} // namespace stories
