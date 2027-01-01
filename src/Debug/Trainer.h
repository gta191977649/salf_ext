#pragma once
#include "Core/Vector.h"
#include <string>

namespace stories
{
    class CWorld;
}

namespace stories::debug
{
    class CDebugMenu;

    class CTrainer
    {
    public:
        void Register(CDebugMenu& menu);
        void Process(CDebugMenu& menu);
        void Update(CDebugMenu& menu);
        void Shutdown();
        void ProtectTestPlayer(CWorld& world, int remote);
        void ScriptSetWantedLimit();
        void AdvanceFlight(CWorld& world, float dtMs);
        void FilterPad(bool focused, bool typing);
        void SetFlightInput(CVector axes, bool fast, bool slow);
        bool Flying() const
        {
            return m_nFlyingPed >= 0;
        }
        bool Invincible() const
        {
            return m_bGod;
        }

    private:
        enum class eAction
        {
            None,
            Spawn,
            God,
            Fly,
            Weather,
            ForceWeather,
            Time,
            Wanted,
            Kill,
            KillEnemies,
            Heal,
            Armour,
            Fix
        };
        struct tRequest
        {
            eAction action = eAction::None;
            int value = 0;
            std::string name;
        } m_Pending;
        void Queue(CDebugMenu& menu, eAction action, int value = 0, std::string name = {});
        void Spawn(CDebugMenu& menu, int source, const std::string& name);
        void SetWanted(CWorld& world, int level);
        void RestoreLimit();
        int m_nPreviousLimit = -1, m_nRaisedLimit = -1;

        // Apply protection only across the host physics step. The original SCM
        // sees and updates its own flags every tick, even while god mode is on.
        struct tProtection
        {
            int handle = -1;
            u32 physical = 0, control = 0, entity = 0;
            bool protectedPlayer = false;
        } m_Player, m_Vehicle;
        void RestoreFrame();
        void ProtectVehicle(int handle);
        void Protect(CWorld& world, int actor, bool playerOnly = false);
        bool m_bGod = false;

        int m_nFlyingPed = -1;
        CVector m_FlightPosition{}, m_FlightInput{}, m_FlightVelocity{};
        CVector m_Forward{0.f, 1.f, 0.f};
        void StopFlight();
    };
} // namespace stories::debug
