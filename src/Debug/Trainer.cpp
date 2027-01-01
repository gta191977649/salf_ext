#include "Debug/Trainer.h"
#include "Debug/DebugMenu.h"
#include "Platform/SA/Addresses.h"

namespace stories::debug
{
    void CTrainer::Queue(CDebugMenu& menu, eAction action, int value, std::string name)
    {
        if (!menu.m_pWorld || !menu.m_Assertion.empty())
            return menu.Notify("No active game.");
        if (m_Pending.action != eAction::None)
            return menu.Notify("Another command is pending.");
        m_Pending = {action, value, std::move(name)};
    }

    void CTrainer::Register(CDebugMenu& menu)
    {
        auto& sys = menu.m_Ui->System();
        const auto byName = [this, &menu](const csys::String& value)
        {
            const auto key = CDebugConsole::VehicleKey(value.m_String);
            const auto matches = menu.m_Ui->FindVehicles(value.m_String);
            if (key.empty() || matches.empty())
                return menu.Notify(std::string("Unknown ") + menu.m_Title +
                                   " vehicle. Use car <name> or press Tab.");
            if (matches.size() > 1 && matches.front() != key)
            {
                std::string options;
                for (size_t i = 0; i < std::min<size_t>(4, matches.size()); ++i)
                    options += (i ? ", " : "") + matches[i];
                return menu.Notify(std::to_string(matches.size()) + " matches: " + options +
                                   (matches.size() > 4 ? ", ..." : "") + " (Tab to cycle)");
            }
            Queue(menu, eAction::Spawn, menu.m_Ui->m_Vehicles.at(matches.front()), matches.front());
        };
        for (const auto* name : {"car", "vn"})
            sys.RegisterCommand(name, "Spawn ahead by vehicle name or fragment. Tab cycles matches.", byName,
                                csys::Arg<csys::String>("name"));
        sys.RegisterCommand(
            "vid", "Spawn ahead by original vehicle ID for the active game",
            [this, &menu](const csys::String& value)
            {
                const int id = CDebugConsole::Number(value.m_String, 65535);
                for (const auto& [name, source] : menu.m_Ui->m_Vehicles)
                    if (id >= 0 && source == id)
                        return Queue(menu, eAction::Spawn, source, name);
                menu.Notify(std::string("Unknown ") + menu.m_Title + " vehicle ID.");
            },
            csys::Arg<csys::String>("id"));
        for (const auto* name : {"god", "godmode", "godemode"})
            sys.RegisterCommand(
                name, "Toggle protection for the player and the vehicle they drive",
                [this, &menu](const csys::String& mode)
                {
                    const auto& arg = mode.m_String;
                    if (!arg.empty() && arg != "on" && arg != "off")
                        return menu.Notify("Usage: god [on|off]");
                    Queue(menu, eAction::God, arg.empty() ? !m_bGod : arg == "on");
                },
                tOptionalWord("on|off"));
        sys.RegisterCommand(
            "kill", "Kill the player, or use kill enemy to target mission enemies",
            [this, &menu](const csys::String& target)
            {
                if (target.m_String.empty())
                    return Queue(menu, eAction::Kill);
                if (target.m_String == "enemy")
                    return Queue(menu, eAction::KillEnemies);
                menu.Notify("Usage: kill [enemy]");
            },
            tOptionalWord("enemy"));
        sys.RegisterCommand(
            "time", "Set the 24-hour clock. Minutes default to 00.",
            [this, &menu](const csys::String& h, const csys::String& m)
            {
                const int hour = CDebugConsole::Number(h.m_String, 23);
                const int minute = m.m_String.empty() ? 0 : CDebugConsole::Number(m.m_String, 59);
                if (hour < 0 || minute < 0)
                    return menu.Notify("Usage: time 0-23 [0-59]");
                Queue(menu, eAction::Time, hour * 60 + minute);
            },
            csys::Arg<csys::String>("hour"), tOptionalWord("minute"));
        sys.RegisterCommand(
            "wanted", "Set wanted stars from 0 to 6. Zero clears pursuit.",
            [this, &menu](const csys::String& arg)
            {
                const int level = CDebugConsole::Number(arg.m_String, 6);
                if (level < 0)
                    return menu.Notify("Usage: wanted 0-6");
                Queue(menu, eAction::Wanted, level);
            },
            csys::Arg<csys::String>("stars"));
        sys.RegisterCommand(
            "wea", "Change the weather once by name or ID. Tab lists names.",
            [this, &menu](const csys::String& arg)
            {
                const int id = CDebugConsole::WeatherId(arg.m_String, menu.m_Ui->m_bVcs);
                if (id < 0)
                    return menu.Notify("Unknown weather. Press Tab after wea and a space.");
                Queue(menu, eAction::Weather, id);
            },
            csys::Arg<csys::String>("id|name"));
        if (menu.m_Ui->m_bVcs)
            sys.RegisterCommand(
                "weather", "Force VCS weather 0..7, -1 releases",
                [this, &menu](int id)
                {
                    if (id < -1 || id > 7)
                        return menu.Notify("Use weather -1 through 7");
                    Queue(menu, eAction::ForceWeather, id);
                },
                csys::Arg<int>("id"));
        sys.RegisterCommand("heal", "Restore full health", [this, &menu]() { Queue(menu, eAction::Heal); });
        sys.RegisterCommand("armor", "Restore full armour", [this, &menu]() { Queue(menu, eAction::Armour); });
        sys.RegisterCommand("fix", "Repair the vehicle you are driving",
                            [this, &menu]() { Queue(menu, eAction::Fix); });
        sys.RegisterCommand("fly", "Toggle flight. WASD move, E up, Q down, left Shift fast, left Alt slow.",
                            [this, &menu]() { Queue(menu, eAction::Fly); });
    }

    namespace
    {
        int DrivenVehicle(sa::CScriptEngine& engine, int actor)
        {
            if (!engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor))
                return -1;
            // Traffic and debug spawns need not have a mission owner.
            engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, actor, sa::tScriptOutput{0});
            const int car = engine.GetResult();
            if (car <= 0 || !engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, car) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, car))
                return -1;
            engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, car, sa::tScriptOutput{0});
            return engine.GetResult() == actor ? car : -1;
        }

        bool HasControl(CWorld& world)
        {
            return (world.m_bHandedOff || (!world.IsVcs() && world.m_bControlReady)) &&
                   !world.m_CutsceneMgr.m_bPlaying && world.m_Player.m_bSpawned &&
                   world.IsPedValid(world.m_Player.m_nActor) && !world.IsRestartingAfterDeath() &&
                   !world.IsRestartingAfterArrest() &&
                   world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_PLAYER_CONTROL_ON,
                                                       world.m_Player.m_nPlayer) &&
                   !world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, world.m_Player.m_nActor);
        }

        int WantedLevel(CWorld& world)
        {
            auto& engine = world.m_ScriptEngine;
            engine.ExecuteCommand(sa::COMMAND_STORE_WANTED_LEVEL, world.m_Player.m_nPlayer, sa::tScriptOutput{0});
            return engine.GetResult();
        }

        u8* Entity(int handle, bool vehicle)
        {
            using namespace sa::addr;
            if (handle < 0 || !*reinterpret_cast<void**>(vehicle ? VehiclePool : PedPool))
                return nullptr;
            return reinterpret_cast<u8*(__cdecl*)(int)>(vehicle ? GetVehicle : GetPed)(handle);
        }

        void ReplaceBits(u32& flags, u32 mask, u32 value)
        {
            flags = (flags & ~mask) | (value & mask);
        }
    } // namespace

    void CTrainer::ScriptSetWantedLimit()
    {
        m_nPreviousLimit = m_nRaisedLimit = -1;
    }

    void CTrainer::RestoreLimit()
    {
        if (m_nPreviousLimit >= 0 && *reinterpret_cast<const int*>(sa::addr::MaximumWantedLevel) == m_nRaisedLimit)
        {
            // SA updates the associated chaos ceiling at the same time.
            sa::CScriptEngine engine;
            engine.ExecuteCommand(sa::COMMAND_SET_MAX_WANTED_LEVEL, m_nPreviousLimit);
        }
        ScriptSetWantedLimit();
    }

    void CTrainer::SetWanted(CWorld& world, int level)
    {
        auto& engine = world.m_ScriptEngine;
        const int limit = *reinterpret_cast<const int*>(sa::addr::MaximumWantedLevel);
        if (level >= 5 && level > limit)
        {
            if (m_nPreviousLimit < 0)
                m_nPreviousLimit = limit;
            engine.ExecuteCommand(sa::COMMAND_SET_MAX_WANTED_LEVEL, level);
            m_nRaisedLimit = level;
        }
        if (level)
            engine.ExecuteCommand(sa::COMMAND_ALTER_WANTED_LEVEL, world.m_Player.m_nPlayer, level);
        else
            engine.ExecuteCommand(sa::COMMAND_CLEAR_WANTED_LEVEL, world.m_Player.m_nPlayer);
        if (!WantedLevel(world))
            RestoreLimit();
    }

    void CTrainer::Process(CDebugMenu& menu)
    {
        RestoreFrame();
        if (m_Pending.action == eAction::None)
            return;
        const auto request = std::exchange(m_Pending, {});
        auto& world = *menu.m_pWorld;
        auto& engine = world.m_ScriptEngine;
        const int actor = world.m_Player.m_nActor;
        const int value = request.value;
        if (request.action == eAction::God && !value)
        {
            m_bGod = false;
            return menu.Reply("God mode disabled");
        }
        if (request.action == eAction::Fly && Flying())
        {
            StopFlight();
            return menu.Reply("Airbrake Disabled");
        }
        if (!HasControl(world))
            return menu.Reply("Wait until you have control of the player.", eFeedTone::Warning);

        auto assist = [&](const char* action)
        { world.m_Scripts.m_Log << "ASSIST debug " << action << " value=" << value << "\n"
                                << std::flush; };
        switch (request.action)
        {
        case eAction::Spawn:
            return Spawn(menu, value, request.name);
        case eAction::KillEnemies:
            return menu.ProcessKillEnemies();
        case eAction::Kill:
            assist("kill");
            StopFlight();
            engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEALTH, actor, 0);
            return menu.Reply("Player death requested");
        case eAction::God:
            assist("god");
            m_bGod = true;
            return menu.Reply("God mode enabled");
        case eAction::Fly:
            if (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor))
                return menu.Reply("Leave the vehicle before flying.", eFeedTone::Warning);
            assist("fly");
            m_nFlyingPed = actor;
            m_FlightPosition = world.GetPosition(actor);
            return menu.Reply("Airbrake Enabled");
        case eAction::Time:
        {
            assist("time");
            engine.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, value / 60, value % 60);
            engine.ExecuteCommand(sa::COMMAND_GET_TIME_OF_DAY, sa::tScriptOutput{0}, sa::tScriptOutput{1});
            char text[40];
            std::snprintf(text, sizeof(text), "Time %02d:%02d", engine.GetResult(), engine.GetResult(1));
            return menu.Reply(text);
        }
        case eAction::ForceWeather:
            assist("weather");
            world.m_Weather.Set(engine, value, value >= 0);
            return menu.Reply(std::string("VCS weather ") + (value < 0 ? "released" : CWeather::names[value]));
        case eAction::Weather:
            assist("weather");
            world.m_Weather.Set(engine, value, true);
            world.m_Weather.Set(engine, -1, false);
            return menu.Reply(std::string("Weather ") + CTimeCycle::names[value]);
        case eAction::Wanted:
            assist("wanted");
            SetWanted(world, value);
            return menu.Reply("Wanted level " + std::to_string(WantedLevel(world)));
        case eAction::Heal:
            assist("heal");
            engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEALTH, actor, int(world.m_PlayerRules.MaxHealth()));
            engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, actor, sa::tScriptOutput{0});
            return menu.Reply("Health " + std::to_string(engine.GetResult()));
        case eAction::Armour:
            assist("armor");
            engine.ExecuteCommand(sa::COMMAND_GET_CHAR_ARMOUR, actor, sa::tScriptOutput{0});
            engine.ExecuteCommand(sa::COMMAND_ADD_ARMOUR_TO_CHAR, actor,
                                  std::max(0, int(world.m_PlayerRules.MaxArmour()) - engine.GetResult()));
            engine.ExecuteCommand(sa::COMMAND_GET_CHAR_ARMOUR, actor, sa::tScriptOutput{0});
            return menu.Reply("Armour " + std::to_string(engine.GetResult()));
        case eAction::Fix:
        {
            const int car = DrivenVehicle(engine, actor);
            if (car < 0)
                return menu.Reply("Drive a vehicle to repair it.", eFeedTone::Warning);
            assist("fix");
            engine.ExecuteCommand(sa::COMMAND_FIX_CAR, car);
            engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, car, sa::tScriptOutput{0});
            return menu.Reply("Vehicle health " + std::to_string(engine.GetResult()));
        }
        case eAction::None:
            break;
        }
    }

    void CTrainer::RestoreFrame()
    {
        using namespace sa::addr;
        if (auto* ped = Entity(m_Player.handle, false))
        {
            auto& physical = *reinterpret_cast<u32*>(ped + PhysicalFlags);
            if (m_Player.protectedPlayer)
            {
                ReplaceBits(physical, PhysicalDamageProofs, m_Player.physical);
                if (auto* data = *reinterpret_cast<u8**>(ped + PedPlayerData))
                    ReplaceBits(*reinterpret_cast<u32*>(data + PlayerDataFlags), PlayerCanBeDamaged,
                                m_Player.control);
            }
            if (Flying())
            {
                ReplaceBits(physical, PhysicalGravity | PhysicalDontApplySpeed, m_Player.physical);
                ReplaceBits(*reinterpret_cast<u32*>(ped + EntityFlagsOffset), EntityUsesCollision,
                            m_Player.entity);
            }
        }
        if (auto* car = Entity(m_Vehicle.handle, true))
        {
            ReplaceBits(*reinterpret_cast<u32*>(car + PhysicalFlags), PhysicalDamageProofs, m_Vehicle.physical);
            ReplaceBits(*reinterpret_cast<u32*>(car + VehicleControlFlags),
                        VehicleCanBeDamaged | VehicleTyresDontBurst, m_Vehicle.control);
        }
        m_Player = m_Vehicle = {};
    }

    void CTrainer::ProtectTestPlayer(CWorld& world, int remote)
    {
        if (!Flying() && !m_bGod && world.m_Player.m_bSpawned)
        {
            Protect(world, world.m_Player.m_nActor, true);
            if (remote >= 0)
                ProtectVehicle(remote);
        }
    }

    void CTrainer::Protect(CWorld& world, int actor, bool playerOnly)
    {
        using namespace sa::addr;
        auto* ped = Entity(actor, false);
        if (!ped)
            return;
        auto& physical = *reinterpret_cast<u32*>(ped + PhysicalFlags);
        auto& entity = *reinterpret_cast<u32*>(ped + EntityFlagsOffset);
        m_Player = {actor, physical, 0, entity};
        if (Flying())
        {
            entity &= ~EntityUsesCollision;
            ReplaceBits(physical, PhysicalGravity | PhysicalDontApplySpeed, PhysicalDontApplySpeed);
            *reinterpret_cast<CVector*>(ped + MoveSpeedOffset) = {};
        }
        if (!m_bGod && !playerOnly)
            return;
        m_Player.protectedPlayer = true;
        physical |= PhysicalDamageProofs;
        if (auto* data = *reinterpret_cast<u8**>(ped + PedPlayerData))
        {
            auto& flags = *reinterpret_cast<u32*>(data + PlayerDataFlags);
            m_Player.control = flags;
            flags &= ~PlayerCanBeDamaged;
        }
        if (!playerOnly)
            ProtectVehicle(DrivenVehicle(world.m_ScriptEngine, actor));
    }

    void CTrainer::ProtectVehicle(int handle)
    {
        using namespace sa::addr;
        if (auto* car = Entity(handle, true))
        {
            auto& proofs = *reinterpret_cast<u32*>(car + PhysicalFlags);
            auto& flags = *reinterpret_cast<u32*>(car + VehicleControlFlags);
            m_Vehicle = {handle, proofs, flags};
            proofs |= PhysicalDamageProofs;
            ReplaceBits(flags, VehicleCanBeDamaged | VehicleTyresDontBurst, VehicleTyresDontBurst);
        }
    }

    void CTrainer::FilterPad(bool focused, bool typing)
    {
        m_FlightInput = {};
        if (!Flying() || *reinterpret_cast<bool*>(sa::addr::MenuActive))
        {
            m_FlightVelocity = {};
            return;
        }
        // Keep camera input, Start and Select. Flight owns movement and action keys.
        auto* pad = reinterpret_cast<short*>(sa::addr::PadState);
        pad[0] = pad[1] = 0;
        std::fill(pad + sa::addr::PadLeftShoulder, pad + 12, 0);
        std::fill(pad + sa::addr::PadSquare, pad + 22, 0);
        if (!focused || typing)
        {
            m_FlightVelocity = {};
            return;
        }
        const auto held = [](int key) { return GetKeyState(key) < 0; };
        SetFlightInput({float(held('D') - held('A')), float(held('W') - held('S')), float(held('E') - held('Q'))},
                       held(VK_LSHIFT), held(VK_LMENU));
    }

    void CTrainer::SetFlightInput(CVector axes, bool fast, bool slow)
    {
        m_FlightInput = axes * ((fast ? 4.f : 1.f) * (slow ? .25f : 1.f));
    }

    void CTrainer::AdvanceFlight(CWorld& world, float dtMs)
    {
        using namespace sa::addr;
        if (!Flying() || !(dtMs > 0.f) || !std::isfinite(dtMs) || m_nFlyingPed != world.m_Player.m_nActor ||
            !HasControl(world) ||
            world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, m_nFlyingPed))
            return;
        const auto camera = *reinterpret_cast<const u8*>(ActiveCam);
        if (camera < 3)
        {
            auto front = *reinterpret_cast<const CVector*>(CamFront + camera * CamSize);
            front.z = 0.f;
            const float length = front.GetLength();
            if (length > .001f)
                m_Forward = front * (1.f / length);
        }
        const CVector right{m_Forward.y, -m_Forward.x, 0.f};
        CVector motion = m_Forward * m_FlightInput.y + right * m_FlightInput.x;
        motion.z = m_FlightInput.z;
        // Integrate the exponential velocity curve over the whole frame. A shorter
        // release keeps precise stops possible even when using the fast modifier.
        const float dt = dtMs * .001f;
        const auto target = motion * 100.f;
        const bool braking = target.GetLength() == 0.f;
        const float tau = braking ? .012f : .045f;
        const float blend = -std::expm1(-dt / tau);
        const auto change = target - m_FlightVelocity;
        const auto travel = target * dt - change * (tau * blend);
        m_FlightPosition = m_FlightPosition + travel;
        m_FlightVelocity = m_FlightVelocity + change * blend;
        if (braking && m_FlightVelocity.GetLength() < .001f)
            m_FlightVelocity = {};
        const auto& p = m_FlightPosition;
        world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES_NO_OFFSET, m_nFlyingPed, p.x, p.y,
                                            p.z);
    }

    void CTrainer::StopFlight()
    {
        m_nFlyingPed = -1;
        m_FlightInput = m_FlightVelocity = {};
        m_Forward = {0.f, 1.f, 0.f};
    }

    void CTrainer::Update(CDebugMenu& menu)
    {
        auto& world = *menu.m_pWorld;
        if (m_nPreviousLimit >= 0 && (!world.m_Player.m_bSpawned || !WantedLevel(world)))
            RestoreLimit();
        if (!m_bGod && !Flying())
            return;
        const int actor = world.m_Player.m_nActor;
        const bool active = HasControl(world);
        if (Flying())
        {
            if (!active || actor != m_nFlyingPed ||
                world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor))
            {
                StopFlight();
                menu.Reply("Airbrake Disabled");
            }
        }
        if (active && (m_bGod || Flying()))
            Protect(world, actor);
    }

    void CTrainer::Shutdown()
    {
        RestoreFrame();
        RestoreLimit();
        *this = {};
    }
} // namespace stories::debug
