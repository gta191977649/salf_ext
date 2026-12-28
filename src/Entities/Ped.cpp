#include "Entities/Ped.h"
#include "World/World.h"
namespace vcs
{
    bool CPed::tScriptState::AllowsGangDamage(int type) const
    {
        // SLUS-21590 0x30AE70 indexes the source gang from PEDTYPE_GANG1.
        return type < 7 || type >= 15 || (damageGangs & (1u << (type - 7)));
    }

    void CPed::tScriptState::SetBoarding(int ped, bool boarding)
    {
        if (!boardingThreats && (!boarding || !threats))
            return;
        auto actor = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(ped);
        if (!actor)
            return;
        // SA's acquaintance event response takes priority over the scripted
        // passenger task. Defer just the script's hostility bits while the
        // follower boards. Keep the VCS mask for the passenger's drive-by.
        auto& hate = *reinterpret_cast<u32*>(actor + sa::addr::PedHate);
        if (boarding)
        {
            boardingThreats |= hate & threats;
            hate &= ~threats;
        }
        else
        {
            hate |= boardingThreats & threats;
            boardingThreats = 0;
        }
    }

    CPed::~CPed()
    {
        if (auto types = *reinterpret_cast<u32**>(sa::addr::PedTypes))
            for (auto [type, mask] : m_OriginalThreats)
                types[type * 5 + 4] = mask;
    }

    void CPed::ProcessPassenger(CWorld& world, int ped, tScriptState& state, uint64_t now)
    {
        auto& engine = world.m_ScriptEngine;
        if (now < state.nextScan || !world.IsPedValid(ped))
            return;
        state.nextScan = now + 200;
        if (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) ||
            !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
        {
            state.driveByTarget = -1;
            return;
        }
        engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, ped, tScriptOutput{0});
        const int car = engine.GetResult();
        if (!world.IsVehicleValid(car))
            return;
        engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, car, tScriptOutput{0});
        if (engine.GetResult() == ped)
            return;
        // Threat bits index original character types. SA may render two of
        // those types using the same civilian or gang relationship group.
        const auto from = world.GetPosition(car, true);
        int target = -1;
        float range = 60.f, best = std::numeric_limits<float>::max();
        if (state.pedFlags[2] & (1ull << 3))
            for (const auto& [other, info] : m_State)
            {
                if (ped == other || unsigned(info.scriptType) >= 32 || !(state.threats & (1u << info.scriptType)) ||
                    !world.IsPedValid(other) || engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, other) ||
                    engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, other, car))
                    continue;
                const auto enemy = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetPed)(other);
                if (!enemy || *reinterpret_cast<const float*>(enemy + sa::addr::PedHealth) <= 0.f)
                    continue;
                const float distance = (world.GetPosition(other) - from).GetLength();
                // Replacing TASK_DRIVE_BY interrupts the aim animation. Keep
                // tracking a live threat when targets pass each other in range.
                // An occupant protected by 0339 is still a threat to the
                // vehicle, but the passengers should prefer exposed shooters.
                const bool protectedOccupant = !info.canBeShotInVehicle &&
                    engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, other);
                const float priority = distance - (other == state.driveByTarget ? 6.f : 0.f) +
                                       (protectedOccupant ? 70.f : 0.f);
                if (distance < 60.f && priority < best)
                {
                    target = other;
                    range = distance;
                    best = priority;
                }
            }
        engine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, ped, int(sa::COMMAND_TASK_DRIVE_BY), tScriptOutput{0});
        const bool active = engine.GetResult() != 7;
        if (target == state.driveByTarget && (active || target < 0))
            return;
        if (target >= 0)
        {
            engine.ExecuteCommand(sa::COMMAND_GET_CHAR_IN_CAR_PASSENGER_SEAT, car, 0, tScriptOutput{0});
            bool right = engine.GetResult() == ped;
            if (!right)
            {
                engine.ExecuteCommand(sa::COMMAND_GET_CHAR_IN_CAR_PASSENGER_SEAT, car, 2, tScriptOutput{0});
                right = engine.GetResult() == ped;
            }
            engine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, ped, tScriptOutput{0});
            const auto weapon = engine.GetResult();
            // eDrivebyStyle::AI_ALL_DIRN, with the seat passed separately.
            engine.ExecuteCommand(sa::COMMAND_TASK_DRIVE_BY, ped, target, -1, 0.f, 0.f, 0.f, 60.f, 8, int(right), 75);
            state.nextScan = now + std::max(500, state.attackInterval);
            if (target != state.driveByTarget)
                world.m_Scripts.m_Log << "DRIVEBY ped=" << ped << " target=" << target << " distance=" << range
                                  << " right=" << right << " weapon=" << weapon << "\n";
        }
        else if (active && state.driveByTarget >= 0)
            engine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, ped);
        state.driveByTarget = target;
    }

    void CPed::ProcessCombat(CWorld& world, uint64_t now)
    {
        auto& engine = world.m_ScriptEngine;
        const auto& player = world.m_Player;
        for (auto& [ped, state] : m_State)
        {
            // A turret attachment can keep the ped's aim task active even
            // after lethal damage. Release it, then give the damage event
            // time to start the native death task before requesting one.
            if ((m_Attached.contains(ped) || state.deathCheck) && world.IsPedValid(ped))
            {
                const auto actor = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetPed)(ped);
                if (actor && *reinterpret_cast<const float*>(actor + sa::addr::PedHealth) <= 0.f)
                {
                    if (m_Attached.erase(ped))
                    {
                        state.attackTarget = -1;
                        state.duckUntil = 0;
                        state.deathCheck = now + 1000;
                        engine.ExecuteCommand(sa::COMMAND_DETACH_CHAR_FROM_CAR, ped);
                    }
                    else if (state.deathCheck && now >= state.deathCheck)
                    {
                        state.deathCheck = 0;
                        if (!engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped))
                            engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEALTH, ped, 0);
                    }
                    continue;
                }
                state.deathCheck = 0;
            }
            if (state.ceaseAttackDelay && world.IsPedValid(ped))
            {
                // The timer belongs to a combat episode. Firing additional
                // rounds must not keep postponing its expiry (0x101098).
                if (!state.attackStarted && engine.ExecuteCommand(sa::COMMAND_IS_CHAR_SHOOTING, ped))
                    state.attackStarted = now;
                if (state.attackStarted && now - state.attackStarted > state.ceaseAttackDelay)
                {
                    state.attackStarted = 0;
                    if (state.attackTarget >= 0 || state.driveByTarget >= 0 || state.threats)
                    {
                        auto actor = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(ped);
                        *reinterpret_cast<u32*>(actor + sa::addr::PedHate) &= ~state.threats;
                        state.attackTarget = state.driveByTarget = -1;
                        state.threats = 0;
                        state.burstEnd = state.nextAttack = 0;
                        state.pedFlags[0] |= 1ull << 39;
                        if (!engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped))
                            engine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, ped);
                    }
                }
            }
            if (state.driveByTarget >= 0 || (state.threats && (state.pedFlags[2] & (1ull << 3))))
                ProcessPassenger(world, ped, state, now);
            if (state.chatUntil && now >= state.chatUntil)
            {
                if (IsValid(engine, player, ped))
                {
                    engine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, ped, int(sa::COMMAND_TASK_CHAT_WITH_CHAR),
                                          tScriptOutput{0});
                    if (engine.GetResult() != 7)
                        engine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, ped);
                }
                state.chatUntil = 0;
            }
            if (state.duckUntil && now >= state.duckUntil)
            {
                if (IsValid(engine, player, ped))
                    engine.ExecuteCommand(sa::COMMAND_TASK_TOGGLE_DUCK, ped, 0);
                state.duckUntil = 0;
            }
            if (ped == player.m_nActor)
                continue;
            // Follow the actual leader, including vehicle transitions. Polling at a
            // bounded rate avoids restarting SA's entry animation on each frame.
            if (state.leader >= 0 && now >= state.nextFollow && IsValid(engine, player, ped))
            {
                state.nextFollow = now + 500;
                const int leader = state.leader;
                if (!IsValid(engine, player, leader) || engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, leader))
                {
                    state.SetBoarding(ped, false);
                    state.leader = -1;
                }
                else if (!engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped))
                {
                    auto car = [&](int who)
                    {
                        if (!engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, who))
                            return -1;
                        engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, who, tScriptOutput{0});
                        return engine.GetResult();
                    };
                    int from = car(ped), to = car(leader);
                    state.SetBoarding(ped, from == -1 && to != -1);
                    const auto task = from != -1 ? sa::COMMAND_TASK_LEAVE_CAR :
                                      to != -1 ? sa::COMMAND_TASK_ENTER_CAR_AS_PASSENGER : sa::COMMAND_TASK_GOTO_CHAR;
                    engine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, ped, int(task), tScriptOutput{0});
                    if ((from == -1 || from != to) && engine.GetResult() == 7)
                    {
                        if (from != -1)
                            engine.ExecuteCommand(task, ped, from);
                        else if (to != -1)
                            engine.ExecuteCommand(task, ped, to, -1, -1);
                        else
                            engine.ExecuteCommand(task, ped, leader, -1, 1.6f);
                        state.followTask = int(task);
                    }
                }
            }
            int target = state.attackTarget;
            if (target < 0 || (!state.nextAttack && state.burstDuration <= 0 && state.attackInterval <= 0))
                continue;
            if (!IsValid(engine, player, ped) || !IsValid(engine, player, target) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, target))
            {
                state.attackTarget = -1;
                continue;
            }
            // 03D6 sets the shoot timer. 03D7 counts from the end of that
            // burst. Let the native kill task pursue and aim until it fires.
            auto active = state.nextAttack ? sa::COMMAND_TASK_AIM_GUN_AT_CHAR : sa::COMMAND_TASK_KILL_CHAR_ON_FOOT;
            engine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, ped, int(active), tScriptOutput{0});
            if (engine.GetResult() == 7)
            {
                state.attackTarget = -1;
                continue;
            }
            if (state.nextAttack)
            {
                if (now >= state.nextAttack)
                {
                    engine.ExecuteCommand(sa::COMMAND_TASK_KILL_CHAR_ON_FOOT, ped, target);
                    state.nextAttack = 0;
                }
                continue;
            }
            if (!state.burstEnd && engine.ExecuteCommand(sa::COMMAND_IS_CHAR_SHOOTING, ped))
                state.burstEnd = now + std::max(0, state.burstDuration);
            if (state.burstEnd && now >= state.burstEnd)
            {
                state.burstEnd = 0;
                // A zero override leaves the pause at SA's current weapon AI default.
                const auto interval = state.attackInterval > 0 ? u32(state.attackInterval) :
                    *reinterpret_cast<const u32*>(sa::addr::GunAttackPeriod);
                state.nextAttack = now + interval;
                engine.ExecuteCommand(sa::COMMAND_TASK_AIM_GUN_AT_CHAR, ped, target, -1);
            }
        }
    }

    bool CPed::SetTypeThreats(int type, u32 threats)
    {
        auto types = *reinterpret_cast<u32**>(sa::addr::PedTypes);
        if (!types || unsigned(type) >= 32)
            return false;
        auto& hate = types[type * 5 + 4];
        m_OriginalThreats.try_emplace(type, hate);
        hate = m_TypeThreats[type] = threats;
        return true;
    }

    bool CPed::IsValid(CScriptEngine& sa, const CPlayerPed& user, int h) const
    {
        return (m_Peds.Contains(h) || (user.m_bSpawned && h == user.m_nActor)) &&
               sa.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, h);
    }
} // namespace vcs
