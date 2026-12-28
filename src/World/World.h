#pragma once
#include "Platform/SA/Addresses.h"
#include "Scripts/ScriptResources.h"
#include "Scripts/ScriptMarkers.h"

#include "Scripts/Script.h"
#include "Platform/SA/ScriptEngine.h"
#include "Renderer/Weather.h"
#include "Renderer/Camera.h"
#include "Renderer/Radar.h"
#include "Renderer/Hud.h"
#include "Entities/Ped.h"
#include "Entities/Vehicle.h"
#include "Entities/Object.h"
#include "Entities/Weapon.h"
#include "Streaming/ModelInfo.h"
#include "Streaming/Streaming.h"
#include "World/EntryExitMgr.h"
#include "World/Garages.h"
#include "World/Rubbish.h"
#include "World/TheZones.h"
#include "World/PathFind.h"
#include "World/Building.h"
#include <optional>
#include "Cutscenes/CutsceneManager.h"
namespace vcs
{
    class CWorld
    {
    public:
        CScriptEngine m_ScriptEngine;
        CWeather m_Weather;
        CTheScripts& m_Scripts;
        CPlayerPed m_Player;
        CModelInfo m_ModelInfo;
        CPed m_Peds;
        CVehicle m_Vehicles;
        CObject m_Objects;
        CGarages m_Garages;
        CRubbish m_Rubbish;
        CTheZones m_Zones;
        CPathFind m_PathFind;
        CBuilding m_Buildings;
        CCamera m_Camera;
        CRadar m_Radar;
        CHud m_Hud;
        CEntryExitManager m_EntryExitMgr;
        CCutsceneMgr m_CutsceneMgr;
        CAERadioTrackManager m_Radio;
        bool m_bHandedOff = false, m_bControlReady = false;
        explicit CWorld(CTheScripts& owner);
        bool IsObjectValid(int id);
        bool IsPedValid(int id);
        bool IsVehicleValid(int id);
        void Process(unsigned dt);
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
        int m_nVisibilityMode = 0;
        struct Shell
        {
            int area, slot;
            CVector position;
        };
        std::vector<Shell> m_Shells;
        std::map<u8*, u8> m_HiddenShells;
        void RestoreShells();
        void HideStaticCopy(int slot, int area, CVector position);
        void SwapShells(int id, CVector at);
        void LoadWorld();
        void SelectArea(int id, CVector at);
        int GetActiveArea(CVector at) const;
        bool SetSwap(u32 hash, int state);
        // SA's SET_*_COORDINATES helpers can replace a deep position with
        // the highest outdoor surface. Preserve explicit VCS coordinates and the
        // conventional -1000 ground query. No edits to SALF's script handlers.
        static CVector ResolveScriptGround(CVector p);
        static bool HasExplicitHeight(CVector p);
        enum class NativeEntity : uintptr_t
        {
            Ped = sa::addr::GetPed,
            Vehicle = sa::addr::GetVehicle,
            Object = sa::addr::GetObjectFromPool
        };
        void PlaceDeep(NativeEntity type, int handle, CVector at, bool useBase = true);
        void PlacePed(int h, CVector at, bool detach = false);
        void PlaceVehicle(int h, CVector at);
        struct tTaxiStop
        {
            CVector position;
            float heading;
        };
        std::vector<tTaxiStop> m_TaxiStarts;
        std::optional<tTaxiStop> m_TaxiDestination;
        struct tClockEvent
        {
            u8 hour, minute;
            uint16_t event;
            bool triggered;
        };
        tClockEvent m_ClockEvent{};
        int m_nMissionFlag = -1;
        struct tCounterStyle
        {
            std::array<u8, 4> colour{255, 255, 255, 255}, background{0, 0, 0, 180};
            std::string text;
            int type = 0, slot = 0, maximum = -1;
        } m_CounterStyle;
        std::map<int, tCounterStyle> m_Counters;
        struct tScriptText
        {
            float x{}, y{}, sx = .5f, sy = 1.f, wrap = 480.f;
            std::array<u8, 4> colour{255, 255, 255, 255};
            bool centred = false;
            std::string text;
        } m_TextStyle;
        std::vector<tScriptText> m_DisplayText;
        int m_nWorldMode = 0;
        float m_fWorldTimer = -1.f;
        bool m_bCameraFlag = false;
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
        std::set<int> m_StreetPickups, m_CarGenerators;
        bool m_bSkipPending = false;
        bool m_bPauseDisabled = false;
        bool m_bHudHidden = true, m_bRadarHidden = false, m_bInteriorRadarHidden = false, m_bFreezeClock = false;
        void UpdateRadar();
        CScriptMarkers m_Markers;
        CScriptHandles m_Fires;
        bool m_bPadWasDown = false, m_bPadRead = false, m_bPadPressed = false;
        void BeginPadFrame();
        CVector GetPosition(int h, bool vehicle = false);
        float Ground(const CVector& p, const char* origin);
        void SkipCutscene();
        void CreatePlayer(const std::vector<tScriptParam>& a);
        bool ProcessScriptCommand(CRunningScript& t, const tScriptCommand& d);
        bool ProcessWorldCommands(CRunningScript& t, const tScriptCommand& d);
        bool ProcessLocateCommands(CRunningScript& t, const tScriptCommand& d);
        bool ProcessExtendedCommands(CRunningScript& t, const tScriptCommand& d);
        bool ProcessMissionCommands(CRunningScript& t, const tScriptCommand& d);
        bool ProcessPedCommands(CRunningScript& t, const tScriptCommand& d);
        bool ProcessVehicleCommands(CRunningScript& t, const tScriptCommand& d);
        bool ProcessObjectCommands(CRunningScript& t, const tScriptCommand& d);
        bool ProcessCameraCommands(CRunningScript& t, const tScriptCommand& d);
    };
} // namespace vcs
