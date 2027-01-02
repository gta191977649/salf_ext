#include "Entities/Ped.h"
#include "Animation/AnimBlendAssociation.h"
#include "Entities/Weapon.h"
#include "World/World.h"
#include "Core/FileMgr.h"

#include <cstdlib>
#include <limits>
namespace stories
{
    bool CPed::tScriptState::AllowsGangDamage(int type) const
    {
        // SLUS-21590 0x30AE70 indexes the source gang from PEDTYPE_GANG1.
        return type < 7 || type >= 15 || (damageGangs & (1u << (type - 7)));
    }

    void CPed::tScriptState::ProcessFootprints(u8* actor, uint64_t now)
    {
        using namespace sa::addr;
        const unsigned mode = (pedFlags[2] >> 12) & 3;
        if (!mode || !actor)
            return;
        // SLUS 0x1FA9F8 ages short counters each PS2 tick and consumes another
        // 20 on a step. The 0x212A64 landing path consumes both feet together.
        const auto ticks = now * 30 / 1000;
        const auto elapsed = ticks >= footprintTime ? ticks - footprintTime : 0;
        footprintTime = ticks;
        if (footprintBudget && footprintBudget < 300)
            footprintBudget -= unsigned(std::min<uint64_t>(footprintBudget, elapsed));
        const auto flags = *reinterpret_cast<const u32*>(actor + PedMovementFlags);
        const bool landed = (flags & (1u << 10)) != 0;
        const bool both = landed && !landing;
        landing = landed;
        auto clump = *reinterpret_cast<void**>(actor + EntityClump);
        if (footprintBudget && clump && (flags & 1) && !(flags & (1u << 8)))
        {
            int foot = -1;
            if (!both)
            {
                // Use the same foot-contact phases as SA CPed::PlayFootSteps.
                auto find = reinterpret_cast<tAssociationState*(__cdecl*)(void*, unsigned)>(GetAssociationById);
                for (unsigned id = 0; id < 3; ++id)
                {
                    auto* walk = find(clump, id);
                    if (!walk || !walk->hierarchy || walk->amount <= .5f || walk->step <= 0.f)
                        continue;
                    const float period = *reinterpret_cast<float*>(static_cast<u8*>(walk->hierarchy) + HierarchyDuration);
                    if (period <= 0.f)
                        continue;
                    for (int side = 0; side < 2; ++side)
                    {
                        const float contact = period * (1.f / 15.f + .5f * side);
                        if (walk->time >= contact && walk->time - walk->step < contact)
                            foot = side;
                    }
                    break;
                }
            }
            if (both || foot >= 0)
            {
                // Mode 1 leaves blood on each step. The other modes only
                // stamp the two-foot landing (SLUS 0x1FAEC8).
                auto* texture = *reinterpret_cast<void**>(BloodPoolTexture);
                if (texture && (mode == 1 || both))
                {
                    using Shadow = void(__cdecl*)(u8, void*, CVector*, float, float, float, float, short,
                                                   u8, u8, u8, float, u32, float);
                    for (int side = 0; side < 2; ++side)
                    {
                        if (!both && foot != side)
                            continue;
                        CVector point{};
                        reinterpret_cast<void(__thiscall*)(void*, CVector&, int, bool)>(GetTransformedBonePosition)(
                            actor, point, side ? 53 : 43, true);
                        reinterpret_cast<Shadow>(AddPermanentShadow)(1, texture, &point, 0.f, .16f, .16f, 0.f,
                                                                     255, both ? 255 : 100, 0, 0, 4.f, 3000, 1.f);
                    }
                }
                footprintBudget -= std::min(footprintBudget, both ? 40u : 20u);
            }
        }
        if (!footprintBudget)
            pedFlags[2] &= ~(3ull << 12);
    }

    void CPed::tScriptState::ClearMovement()
    {
        seekingCoordinate = guarding = guardPending = false;
        routeId = formationTarget = -1;
        coordinateSpeed = 0;
        pathTask = 0;
        destroyVehicle = destroyObject = -1;
        guardRadius = -1.f;
        pedFlags[0] &= ~(1ull << 40);
    }

    void CPed::ProcessFormation(CWorld& world, int ped, tScriptState& state)
    {
        auto& engine = world.m_ScriptEngine;
        const int leader = state.formationTarget;
        if (!world.IsPedValid(leader) || engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, leader))
        {
            state.ClearMovement();
            return;
        }
        if (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) ||
            engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
            return;
        // LCS eFormation is relative to the target's axes. Undefined uses
        // the target origin. Do not set a group leader or auto-board cars.
        constexpr int directions[][2] = {
            {0, 0}, {0, -1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}, {-1, 0}, {1, 0}, {0, 1}};
        const auto& dir = directions[state.formation];
        const float spacing = 1.75f * (1.f + .25f * float(std::rand()) / float(RAND_MAX));
        engine.ExecuteCommand(sa::COMMAND_GET_OFFSET_FROM_CHAR_IN_WORLD_COORDS, leader, dir[0] * spacing,
                              dir[1] * spacing, 0.f, sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
        const CVector goal{engine.GetFloatResult(0), engine.GetFloatResult(1), engine.GetFloatResult(2)};
        const float distance = (goal - world.GetPosition(ped)).GetLength();
        if (distance <= 1.f)
            return;
        const auto target = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetPed)(leader);
        const int speed = distance > 3.f ? 6 : std::clamp(*reinterpret_cast<const int*>(target + sa::addr::PedMoveState), 4, 7);
        if (state.pathTask && state.coordinateSpeed == speed && (goal - state.destination).GetLength() < .7f)
        {
            engine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, ped, state.pathTask, sa::tScriptOutput{0});
            if (engine.GetResult() != 7)
                return;
        }
        state.destination = goal;
        state.coordinateSpeed = speed;
        state.pathTask = int(sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD);
        engine.ExecuteCommand(sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD, ped, goal.x, goal.y, goal.z, speed, -1);
    }

    void CPed::ProcessRoute(CWorld& world, int ped, tScriptState& state)
    {
        auto& engine = world.m_ScriptEngine;
        const auto route = m_Routes.find(state.routeId);
        if (route == m_Routes.end() || route->second.points.size() < 2)
        {
            state.ClearMovement();
            return;
        }
        if (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) ||
            engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
            return;
        const auto& points = route->second.points;
        const auto pos = world.GetPosition(ped);
        if (state.pathTask)
        {
            const auto delta = pos - state.destination;
            if (delta.x * delta.x + delta.y * delta.y >= 1.f)
            {
                engine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, ped, state.pathTask, sa::tScriptOutput{0});
                if (engine.GetResult() != 7)
                    return;
            }
            else
                state.routePoint += state.routeStep;
        }
        // The first node is the route origin. LCS starts by seeking node one.
        if (state.routePoint < 0 || state.routePoint >= int(points.size()))
        {
            if (state.routeMode == 1)
            {
                state.ClearMovement();
                state.pedFlags[0] |= 1ull << 40;
                return;
            }
            if (state.routeMode == 2)
            {
                state.routeStep = -state.routeStep;
                state.routePoint = state.routeStep < 0 ? int(points.size()) - 2 : 1;
            }
            else
                state.routePoint = 0;
        }
        const auto target = points[state.routePoint];
        state.destination = target;
        const auto task = state.ShouldUsePathNodes(pos) ? sa::COMMAND_TASK_FOLLOW_PATH_NODES_TO_COORD
                                                        : sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD;
        state.pathTask = int(task);
        engine.ExecuteCommand(task, ped, target.x, target.y, target.z, m_Running.contains(ped) ? 6 : 4, -1);
    }

    int CPed::CollectAreaPeds(CVector centre, float radius, uint64_t owner)
    {
        using namespace sa::addr;
        const int group = m_nNextAreaGroup;
        m_nNextAreaGroup = group == std::numeric_limits<int>::max() ? 0 : group + 1;
        int16_t count = 0;
        u8* entities[64]{};
        using tFind = void(__cdecl*)(const CVector&, float, bool, int16_t*, int16_t, u8**, bool, bool, bool, bool, bool);
        reinterpret_cast<tFind>(FindObjectsInRange)(centre, radius, true, &count, 64, entities, false, true, true,
                                                     false, false);
        auto add = [&](u8* actor)
        {
            if (!actor || actor[PedCreatedByOffset] == 2)
                return;
            const int type = *reinterpret_cast<const int*>(actor + PedTypeOffset);
            if (type < 4 || type == 6)
                return;
            const int handle = reinterpret_cast<int(__cdecl*)(const void*)>(GetPedReference)(actor);
            tAreaMember* slot = nullptr;
            for (auto& member : m_AreaMembers)
            {
                if (member.group == group && member.ped == handle)
                    return;
                if (!slot && member.group < 0)
                    slot = &member;
            }
            if (slot)
                *slot = {group, handle, owner};
        };
        for (int i = 0; i < count; ++i)
        {
            auto* entity = entities[i];
            if ((entity[EntityTypeOffset] & 7) == 3)
                add(entity);
            else if ((entity[EntityTypeOffset] & 7) == 2)
            {
                // The driver and eight passenger pointers are contiguous in SA.
                auto occupants = reinterpret_cast<u8**>(entity + VehicleDriver);
                for (int seat = 0; seat <= 8; ++seat)
                    add(occupants[seat]);
            }
        }
        return group;
    }

    void CPed::tScriptState::StartMovement(float x, float y)
    {
        // The three walk, run and sprint commands all clear the same latch.
        ClearMovement();
        destination = {x, y, 0.f};
        seekingCoordinate = true;
    }

    bool CPed::tScriptState::ShouldUsePathNodes(CVector position) const
    {
        if (!(pedFlags[0] & (1ull << 30)))
            return false;
        // SLUS 0x204A70 checks the 0557 flag before requesting another
        // path. 0x204AC4 compares horizontal distance with the square
        // of the signed byte from 0558. Arrival has a separate threshold.
        if (!(pedFlags[2] & (1ull << 41)))
            return true;
        const auto delta = destination - position;
        return delta.x * delta.x + delta.y * delta.y >= pathSearchRadius * pathSearchRadius;
    }

    void CPed::tScriptState::CheckArrival(CVector position)
    {
        // SLUS 0x3BC348 sets a half-unit radius. 0x3BEFD0 drops Z
        // before testing distance and 0x3BF184 latches completion.
        const auto delta = position - destination;
        if (seekingCoordinate && delta.x * delta.x + delta.y * delta.y <= 0.25f)
        {
            pedFlags[0] |= 1ull << 40;
            seekingCoordinate = false;
            pathTask = 0;
        }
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

    namespace
    {
        // LCS CPed::ProcessObjective seeks a leader on foot up to a two
        // metre radius. Near a stationary leader, SA's seek task can choose
        // an approach on the far side, even past the edge of a narrow pier.
        bool SeekNearbyLeader(CWorld& world, int ped, CPed::tScriptState& state)
        {
            const auto position = world.GetPosition(ped);
            const auto delta = world.GetPosition(state.leader) - position;
            const auto distance = delta.GetLength();
            if (distance >= 5.f || std::abs(delta.z) > 1.f)
                return false;
            auto& engine = world.m_ScriptEngine;
            if (state.followTask == int(sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD))
            {
                engine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, ped, state.followTask, sa::tScriptOutput{0});
                if (engine.GetResult() != 7)
                    return true;
                state.followTask = -1;
            }
            if (distance <= 2.f)
                return true;
            const auto approach = delta * ((distance - 2.f) / distance);
            const auto goal = position + approach;
            using Clear = bool(__cdecl*)(const CVector&, const CVector&, bool, bool, bool, bool, bool, bool, bool);
            auto clear = reinterpret_cast<Clear>(sa::addr::GetIsLineOfSightClear);
            if (!clear(position, goal, true, true, false, true, false, false, false))
                return false;
            const int steps = int(std::ceil(distance - 2.f));
            for (int step = 1; step <= steps; ++step)
            {
                const auto point = position + approach * (float(step) / float(steps));
                if (clear(point, point - CVector{0.f, 0.f, 2.f}, true, false, false, true, true, false, false))
                    return false;
            }
            const int speed = distance <= 3.f ? 4 : 6;
            state.followTask = int(sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD);
            engine.ExecuteCommand(sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD, ped, goal.x, goal.y, goal.z, speed, -1);
            return true;
        }

        // SLUS 0x2048F0 and 0x205120 test the ped's current seek direction,
        // including intermediate path nodes. SA stores these on the active task.
        void CheckGroundAhead(u8* actor, CVector position)
        {
            using namespace sa::addr;
            auto intel = *reinterpret_cast<u8**>(actor + PedIntelligence);
            auto matrix = *reinterpret_cast<u8**>(actor + 0x14);
            if (!intel || !matrix)
                return;
            auto find = reinterpret_cast<u8*(__thiscall*)(void*, int)>(FindActiveTaskByType);
            auto task = find(intel + IntelligenceTaskManager, TaskGoToPoint);
            if (!task)
                task = find(intel + IntelligenceTaskManager, TaskGoToPointFine);
            if (!task)
                return;
            const auto destination = *reinterpret_cast<const CVector*>(task + GoToTargetPoint);
            const auto forward = *reinterpret_cast<const CVector*>(matrix + 0x10);
            if (!(destination - position).IsInsideCone(forward, .9396f))
                return;
            auto& speed = *reinterpret_cast<CVector*>(actor + MoveSpeedOffset);
            if (speed.x * forward.x + speed.y * forward.y <= 0.f)
                return;

            // 0x396EC0 samples one metre ahead. In the water branch test
            // between the water surface and the ped. On land the limits are
            // +0.30 and -1.50 (0x3993B0). Only world geometry provides footing.
            const auto ahead = position + forward;
            auto start = ahead + CVector{0.f, 0.f, .3f};
            auto end = ahead - CVector{0.f, 0.f, 1.5f};
            float water = 0.f;
            if (reinterpret_cast<bool(__cdecl*)(float, float, float, float&, u8, CVector*)>(
                    GetWaterLevel)(ahead.x, ahead.y, ahead.z, water, 0, nullptr))
            {
                start.z = ahead.z;
                end.z = water;
            }
            auto clear = reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, bool, bool,
                                                        bool, bool, bool, bool, bool)>(GetIsLineOfSightClear);
            // Keep the SA task and the SCM destination. A failed probe stops
            // this approach only. Re-evaluate when the next step is available.
            if (clear(start, end, true, false, false, false, false, false, false))
                speed.x = speed.y = 0.f;
        }

        // SLUS-21590 0x203A98 and 0x203BA0 add up to half the
        // script override. A zero override keeps the engine default.
        uint64_t CombatDuration(int duration)
        {
            const auto base = uint64_t(std::max(0, duration));
            return base + (base / 2 * std::rand()) / (uint64_t(RAND_MAX) + 1);
        }
    }

    void CPed::ProcessPassenger(CWorld& world, int ped, tScriptState& state, uint64_t now)
    {
        auto& engine = world.m_ScriptEngine;
        const bool timed = state.driveByTarget >= 0 && (state.burstDuration > 0 || state.attackInterval > 0);
        if ((!timed && now < state.nextScan) || !world.IsPedValid(ped))
            return;
        if (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) ||
            !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
        {
            state.driveByTarget = state.driveByCar = state.driveByClip = -1;
            state.driveByBurstEnd = state.driveByResume = 0;
            state.nextScan = now + 200;
            return;
        }
        // 03D6 and 03D7 alternate a burst with a pause. Retain the aim
        // task during the pause. Recreating it would add SA's random delay
        // and a fresh lean-out animation to every burst.
        u8* task = nullptr;
        if (timed)
        {
            using namespace sa::addr;
            auto actor = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(ped);
            auto intel = actor ? *reinterpret_cast<u8**>(actor + PedIntelligence) : nullptr;
            if (intel)
                task = reinterpret_cast<u8*(__thiscall*)(void*, int)>(FindActiveTaskByType)(
                    intel + IntelligenceTaskManager, TaskGangDriveBy);
            auto expected = state.driveByCar >= 0
                ? reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(state.driveByCar)
                : reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(state.driveByTarget);
            if (task && (!expected || *reinterpret_cast<u8**>(task + DriveByTarget) != expected))
                task = nullptr;
            if (task && actor[PedActiveWeaponSlot] < 13)
            {
                auto weapon = actor + PedWeapons + actor[PedActiveWeaponSlot] * WeaponSize;
                const int source = world.m_ModelInfo.WeaponSource(ped, *reinterpret_cast<const int*>(weapon),
                                                                   actor[PedActiveWeaponSlot]);
                auto config = world.m_ModelInfo.m_SourceWeapons.find(source);
                const int clip = *reinterpret_cast<const int*>(weapon + WeaponClip);
                const bool shot = state.driveByClip > clip && clip >= 0;
                state.driveByClip = clip;
                if (shot && clip == 0 && config != world.m_ModelInfo.m_SourceWeapons.end() &&
                    *reinterpret_cast<const u32*>(weapon + WeaponState) == WeaponReloading)
                    *reinterpret_cast<u32*>(weapon + WeaponNextShot) =
                        *reinterpret_cast<const u32*>(TimeInMilliseconds) + config->second.reload;
                if (shot && CFileMgr::HasArgument(" -stories-probe"))
                    world.m_Scripts.m_Log << "DRIVEBY shot ped=" << ped << " ms=" << now << " clip=" << clip << "\n";
                if (!state.driveByBurstEnd && now >= state.driveByResume &&
                    (shot || engine.ExecuteCommand(sa::COMMAND_IS_CHAR_SHOOTING, ped)))
                    state.driveByBurstEnd = now + CombatDuration(state.burstDuration);
                if (state.driveByBurstEnd && now >= state.driveByBurstEnd)
                {
                    const auto pause = state.attackInterval > 0 ? CombatDuration(state.attackInterval) :
                        *reinterpret_cast<const u32*>(GunAttackPeriod);
                    state.driveByResume = state.driveByBurstEnd + pause;
                    state.driveByBurstEnd = 0;
                }
                // SA 1.0 US 0x62D622 / 0x62D818. Preserve native LOS, aim,
                // reload, abort and weapon fire. Only control the AI cooldown.
                if (task[DriveByNextCommand] <= 3 && task[DriveByLastCommand] <= 3)
                {
                    const bool pause = now < state.driveByResume;
                    *reinterpret_cast<int16_t*>(task + DriveByTimer) = pause ? 1000 : 0;
                    if (pause)
                    {
                        task[DriveByNextCommand] = 1;
                        task[DriveByShots] = 0;
                    }
                }
            }
        }
        if (now < state.nextScan)
            return;
        state.nextScan = now + 200;
        engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, ped, sa::tScriptOutput{0});
        const int car = engine.GetResult();
        if (!world.IsVehicleValid(car))
            return;
        engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, car, sa::tScriptOutput{0});
        if (engine.GetResult() == ped)
            return;
        // Threat bits index original character types. SA may render two of
        // those types using the same civilian or gang relationship group.
        const auto from = world.GetPosition(car, true);
        int target = -1;
        int targetCar = -1;
        engine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, ped, sa::tScriptOutput{0});
        const auto weapon = engine.GetResult();
        const auto profile = world.m_ModelInfo.m_SourceWeapons.find(world.m_ModelInfo.WeaponSource(ped, weapon));
        const float radius = profile == world.m_ModelInfo.m_SourceWeapons.end() ? 60.f : profile->second.range;
        float range = radius, best = std::numeric_limits<float>::max();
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
                const auto to = world.GetPosition(other);
                const float distance = (to - from).GetLength();
                // 0344 excludes threats behind scenery. Ignore both vehicles and
                // their occupants when checking an occupant's line of fire.
                if (state.pedFlags[1] & (1ull << 39))
                {
                    using Clear = bool(__cdecl*)(const CVector&, const CVector&, bool, bool, bool, bool, bool, bool, bool);
                    const auto clear = reinterpret_cast<Clear>(sa::addr::GetIsLineOfSightClear);
                    if (!clear(from + CVector{0.f, 0.f, .6f}, to + CVector{0.f, 0.f, .5f},
                               true, false, false, true, false, true, false))
                        continue;
                }
                // Replacing TASK_DRIVE_BY interrupts the aim animation. Keep
                // tracking a live threat when targets pass each other in range.
                // An occupant protected by 0339 is still a threat to the
                // vehicle, but the passengers should prefer exposed shooters.
                const bool protectedOccupant = !info.canBeShotInVehicle &&
                    engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, other);
                const float priority = distance - (other == state.driveByTarget ? 6.f : 0.f) -
                                       (other == state.preferredTarget && distance < 20.f ? 140.f : 0.f) +
                                       (protectedOccupant ? 70.f : 0.f);
                if (distance < radius && priority < best)
                {
                    target = other;
                    targetCar = -1;
                    if (protectedOccupant)
                    {
                        engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, other, sa::tScriptOutput{0});
                        targetCar = engine.GetResult();
                    }
                    range = distance;
                    best = priority;
                }
            }
        engine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, ped, int(sa::COMMAND_TASK_DRIVE_BY), sa::tScriptOutput{0});
        const bool active = engine.GetResult() != 7;
        if (target == state.driveByTarget && targetCar == state.driveByCar && (active || task || target < 0))
            return;
        if (target >= 0)
        {
            const bool right = CVehicle::GetPassenger(car, 0) == ped || CVehicle::GetPassenger(car, 2) == ped;
            // eDrivebyStyle::AI_ALL_DIRN, with the seat passed separately.
            engine.ExecuteCommand(sa::COMMAND_TASK_DRIVE_BY, ped, targetCar < 0 ? target : -1, targetCar,
                                  0.f, 0.f, 0.f, radius, 8, int(right), 75);
            state.driveByClip = -1;
            state.nextScan = now + 500;
            if (target != state.driveByTarget)
                world.m_Scripts.m_Log << "DRIVEBY ped=" << ped << " target=" << target << " distance=" << range
                                      << " right=" << right << " weapon=" << weapon << " car=" << targetCar
                                      << " ms=" << now << "\n";
        }
        else if (active && state.driveByTarget >= 0)
            engine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, ped);
        if (target < 0 || !timed)
            state.driveByBurstEnd = 0;
        state.driveByTarget = target;
        state.driveByCar = targetCar;
    }

    bool CPed::CanReachCar(CWorld& world, int ped, int vehicle) const
    {
        // SLUS-21590 0x3BCCEC and 0x3BDCB0 use the same 3D range for search and approach.
        const auto origin = world.GetPosition(ped);
        return (world.GetPosition(vehicle, true) - origin).GetLength() <= 50.f * m_nEnterCarRange;
    }

    bool CPed::AddToCollective(int group, int ped, uint64_t owner)
    {
        // US 0x11B3F0 succeeds on duplicate membership even if the pool is full.
        auto& list = m_Collectives.at(group);
        if (std::find(list.members.begin(), list.members.end(), ped) != list.members.end())
            return true;
        size_t used = 0;
        for (auto& item : m_Collectives)
            used += item.members.size();
        if (used >= 32)
            return false;
        list.owner = owner;
        list.members.insert(list.members.begin(), ped);
        return true;
    }

    void CPed::RemoveFromCollectives(int ped)
    {
        for (auto& group : m_Collectives)
            std::erase(group.members, ped);
    }

    void CPed::ProcessCollectives(CWorld& world, uint64_t now)
    {
        // 0x11C958 polls one list every eight game frames. 04FD requests
        // the current list immediately, without advancing the round robin.
        const uint64_t frame = now * 30 / 1000;
        if (!m_bRefreshCollectives && (frame >> 3) == (m_nCollectiveFrame >> 3))
            return;
        m_nCollectiveFrame = frame;
        m_bRefreshCollectives = false;
        auto& group = m_Collectives[(frame >> 4) & 3];
        if (group.opponents < 0 || group.members.empty())
            return;
        auto& engine = world.m_ScriptEngine;
        auto alive = [&](int ped)
        {
            return world.IsPedValid(ped) && !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped);
        };
        auto& enemies = m_Collectives[group.opponents].members;
        struct tPairing
        {
            int opponent;
            std::vector<int> candidates;
        };
        std::vector<tPairing> pairs;
        std::map<int, int> assignments;
        for (int enemy : enemies)
        {
            if (!alive(enemy))
                continue;
            const auto at = world.GetPosition(enemy);
            tPairing match{enemy, {}};
            for (int actor : group.members)
                if (actor != enemy && alive(actor) &&
                    (world.GetPosition(actor) - at).GetLength() < std::abs(group.radius))
                {
                    match.candidates.push_back(actor);
                    if (match.candidates.size() == 4)
                        break;
                }
            if (!match.candidates.empty())
                pairs.push_back(std::move(match));
        }
        // 0x11C360 prioritises opponents with fewer candidates. The
        // remaining attackers take the nearest live target, even outside
        // the initial matching radius.
        std::stable_sort(pairs.begin(), pairs.end(), [](const auto& a, const auto& b)
                         { return a.candidates.size() < b.candidates.size(); });
        std::map<int, int> objectives;
        for (auto& match : pairs)
        {
            int selected = match.candidates.front();
            for (int actor : match.candidates)
                if (assignments[actor] < assignments[selected])
                    selected = actor;
            ++assignments[selected];
            objectives[selected] = match.opponent;
        }
        for (int ped : group.members)
        {
            if (ped == world.m_Player.m_nActor || !alive(ped))
                continue;
            auto& state = m_State[ped];
            int target = -1;
            if (objectives.contains(ped))
                target = objectives.at(ped);
            else
            {
                auto at = world.GetPosition(ped);
                float best = std::numeric_limits<float>::max();
                for (int enemy : enemies)
                    if (ped != enemy && alive(enemy))
                    {
                        auto distance = (world.GetPosition(enemy) - at).GetLength();
                        if (distance < best)
                        {
                            target = enemy;
                            best = distance;
                        }
                    }
            }
            if (target == state.attackTarget)
            {
                if (target < 0 || state.nextAttack)
                    continue;
                engine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, ped,
                                      int(sa::COMMAND_TASK_KILL_CHAR_ON_FOOT), sa::tScriptOutput{0});
                if (engine.GetResult() != 7)
                    continue;
            }
            state.ClearMovement();
            state.attackTarget = target;
            state.nextAttack = state.burstEnd = 0;
            if (target < 0)
                engine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, ped);
            else
                engine.ExecuteCommand(sa::COMMAND_TASK_KILL_CHAR_ON_FOOT, ped, target);
        }
    }

    bool CPed::ControlHeliGun(CWorld& world, int actor, bool vehicle, int target, bool aim)
    {
        // SLUS-21590 217AF8. The idle association also establishes the
        // mounted pose when the first command has no target.
        using namespace sa::addr;
        auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(actor);
        auto clump = ped ? *reinterpret_cast<void**>(ped + EntityClump) : nullptr;
        if (!clump)
            return false;
        auto& engine = world.m_ScriptEngine;
        if (!engine.ExecuteCommand(sa::COMMAND_HAS_ANIMATION_LOADED, "vcposes"))
        {
            engine.ExecuteCommand(sa::COMMAND_REQUEST_ANIMATION, "vcposes");
            engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
        }
        auto block = reinterpret_cast<u8*(__cdecl*)(const char*)>(GetAnimationBlock)("vcposes");
        if (!block || !block[AnimBlockLoaded])
            return false;
        auto& state = m_State[actor];
        const auto& manager = world.m_CutsceneMgr.m_Animations;
        const auto find = reinterpret_cast<tAssociationState*(__cdecl*)(void*, const char*)>(GetAssociation);
        auto pose = [&](int id)
        {
            const auto* motion = manager.Find(89, id);
            if (!motion)
                return false;
            const char* name = motion->clip.c_str();
            if (auto current = find(clump, name); current && current->delta >= 0.f)
                return true;
            auto hierarchy = reinterpret_cast<void*(__cdecl*)(const char*, void*)>(GetAnimation)(name, block);
            if (!hierarchy)
                return false;
            const auto* old = manager.Find(89, id == 413 ? 414 : 413);
            if (old)
                if (auto previous = find(clump, old->clip.c_str()))
                {
                    previous->flags |= CAnimBlendAssociation::REMOVE_ON_BLEND;
                    previous->delta = -1000.f;
                }
            return reinterpret_cast<tAssociationState*(__cdecl*)(void*, void*, int, float)>(
                       BlendAnimation)(clump, hierarchy, CAnimBlendAssociation::ToScriptFlags(motion->flags), 1.f) != nullptr;
        };
        constexpr auto mounted = 1ull << 32;
        if (!(state.pedFlags[2] & mounted))
        {
            if (!pose(414))
                return false;
            state.pedFlags[2] |= mounted;
        }
        if (!aim)
            return pose(414);
        if (vehicle ? !world.IsVehicleValid(target) : !world.IsPedValid(target))
            return true; // Retail leaves the current pose unchanged for a null target.
        auto matrix = reinterpret_cast<u8*(__thiscall*)(void*)>(GetPlaceableMatrix)(ped);
        if (!matrix || !pose(413))
            return false;
        const auto at = world.GetPosition(target, vehicle);
        auto delta = at - *reinterpret_cast<const CVector*>(matrix + 0x30);
        const float length = delta.GetLength();
        delta = length > 0.f ? delta * (1.f / length) : CVector{1.f, 0.f, 0.f};
        const auto& right = *reinterpret_cast<const CVector*>(matrix);
        const auto& forward = *reinterpret_cast<const CVector*>(matrix + 0x10);
        const auto* name = manager.Find(89, 413)->clip.c_str();
        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_ANIM_CURRENT_TIME, actor, name, sa::tScriptOutput{0});
        const float time = engine.GetFloatResult(0);
        const float goal = .5f * (1.f + right.x * delta.x + right.y * delta.y + right.z * delta.z);
        engine.ExecuteCommand(sa::COMMAND_SET_CHAR_ANIM_CURRENT_TIME, actor, name,
                              std::clamp(time + .1f * (goal - time), 0.f, 1.f));
        engine.ExecuteCommand(sa::COMMAND_SET_CHAR_ANIM_SPEED, actor, name, 0.f);
        if (forward.x * delta.x + forward.y * delta.y + forward.z * delta.z <= 0.f)
            return true;

        // 216690 alternates a burst and an attack cooldown. Once a burst
        // has started SA still checks the equipped gun's ammo and cadence.
        const auto now = world.m_Scripts.m_VM.m_nClock;
        if (!state.burstEnd && !state.nextAttack)
        {
            if (std::rand() & 1)
                state.nextAttack = 1;
            else
                state.burstEnd = 1;
            return true;
        }
        if (state.nextAttack)
        {
            if (now > state.nextAttack)
            {
                state.burstEnd = now + (state.burstDuration > 0 ? CombatDuration(state.burstDuration)
                                                               : 500 + std::rand() % 500);
                state.nextAttack = 0;
            }
            return true;
        }
        if (now > state.burstEnd)
        {
            state.nextAttack = now + (state.attackInterval > 0 ? CombatDuration(state.attackInterval) : 500);
            state.burstEnd = 0;
        }
        CWeapon::FireAtEntity(world.m_ModelInfo, actor, ped, vehicle, target, at);
        return true;
    }

    bool CPed::IsGrabbed(CWorld& world, int victim) const
    {
        // SLUS 0x32C518 requires the victim state and a live ped link.
        // A pose played independently by a script is not a grapple.
        if (victim < 0 || victim != m_Grab.victim || !world.IsPedValid(victim) ||
            !world.IsPedValid(m_Grab.attacker))
            return false;
        auto& engine = world.m_ScriptEngine;
        const auto active = [&](int ped, int id)
        {
            const auto* clip = world.m_CutsceneMgr.m_Animations.Find(63, id);
            return clip && !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) &&
                   engine.ExecuteCommand(sa::COMMAND_IS_CHAR_PLAYING_ANIM, ped, clip->clip.c_str());
        };
        return active(m_Grab.attacker, m_Grab.holding ? 264 : 263) && active(victim, m_Grab.holding ? 267 : 265);
    }

    void CPed::ProcessGrab(CWorld& world, uint64_t now)
    {
        const auto& player = world.m_Player;
        auto& engine = world.m_ScriptEngine;
        // Map VCS PUGR to the fourth SA melee input. Read the action after
        // SA's pad remapping and its controls-disabled check.
        const bool down = world.m_bHandedOff && !world.m_CutsceneMgr.m_bPlaying &&
            reinterpret_cast<u8(__thiscall*)(void*, bool)>(sa::addr::GetMeleeAttack)(
                reinterpret_cast<void*>(sa::addr::PadState), false) == 4;
        const bool pressed = down && !m_bGrabDown;
        m_bGrabDown = down;
        if (!pressed && m_Grab.victim < 0)
            return;
        const auto& animations = world.m_CutsceneMgr.m_Animations;
        const auto available = [&](int h)
        {
            return world.IsPedValid(h) && !m_Attached.contains(h) &&
                   !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, h) &&
                   !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, h);
        };
        const auto play = [&](int actor, int id, bool loop)
        {
            const auto* clip = animations.Find(63, id);
            engine.ExecuteCommand(sa::COMMAND_TASK_PLAY_ANIM_NON_INTERRUPTABLE, actor, clip->clip.c_str(),
                                  "vcposes", 8.f, int(loop), 0, 0, 0, -1);
        };
        if (m_Grab.victim >= 0)
        {
            const auto [actor, victim, started, holding] = m_Grab;
            const auto stop = [&](int ped, int id)
            {
                const auto* clip = animations.Find(63, id);
                if (clip && available(ped) &&
                    engine.ExecuteCommand(sa::COMMAND_IS_CHAR_PLAYING_ANIM, ped, clip->clip.c_str()))
                    engine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, ped);
            };
            if (world.m_bHandedOff && actor == player.m_nActor && available(actor) && available(victim) &&
                (world.GetPosition(actor) - world.GetPosition(victim)).GetLength() < 1.8f)
            {
                if (IsGrabbed(world, victim))
                {
                    if (!holding && down)
                    {
                        const auto* clip = animations.Find(63, 263);
                        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_ANIM_CURRENT_TIME, actor, clip->clip.c_str(),
                                              sa::tScriptOutput{0});
                        if (engine.GetFloatResult(0) >= .88f)
                        {
                            play(actor, 264, true);
                            play(victim, 267, true);
                            m_Grab = {actor, victim, now, true};
                        }
                    }
                    if (!holding || down)
                        return;
                }
                else if (now - started < 150)
                    return; // Let SA install the two animation tasks.
            }
            stop(actor, holding ? 264 : 263);
            stop(victim, holding ? 267 : 265);
            m_Grab = {};
            return;
        }
        const int actor = player.m_nActor;
        if (!available(actor))
            return;
        engine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, actor, sa::tScriptOutput{0});
        if (engine.GetResult() != 0)
            return;
        for (const auto& [victim, owner] : m_Peds.Entries())
        {
            if (victim == actor || !available(victim) ||
                !engine.ExecuteCommand(sa::COMMAND_IS_PLAYER_TARGETTING_CHAR, player.m_nPlayer, victim))
                continue;
            const auto delta = world.GetPosition(victim) - world.GetPosition(actor);
            if (delta.GetLength() > 1.5f || std::abs(delta.z) > .6f || !m_State[victim].canBeGrabbed)
                return;
            for (int id : {263, 264, 265, 267})
                if (!animations.Find(63, id))
                    return;
            if (!engine.ExecuteCommand(sa::COMMAND_HAS_ANIMATION_LOADED, "vcposes"))
            {
                engine.ExecuteCommand(sa::COMMAND_REQUEST_ANIMATION, "vcposes");
                engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
                if (!engine.ExecuteCommand(sa::COMMAND_HAS_ANIMATION_LOADED, "vcposes"))
                    return;
            }
            engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, actor, delta.Heading());
            engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, victim, (delta * -1.f).Heading());
            play(actor, 263, false);
            play(victim, 265, false);
            m_Grab = {actor, victim, now, false};
            return;
        }
    }

    void CPed::ProcessObjectAttack(CWorld& world, int ped, tScriptState& state)
    {
        auto& engine = world.m_ScriptEngine;
        if (!world.IsPedValid(ped) || engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) ||
            !world.m_Objects.Exists(engine, state.destroyObject))
        {
            state.destroyObject = -1;
            return;
        }
        // Use the native shooting task. SA resolves aiming, collisions and
        // damage. Re-issuing a task while it is active would restart aiming.
        engine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, ped, int(sa::COMMAND_TASK_SHOOT_AT_COORD),
                              sa::tScriptOutput{0});
        if (engine.GetResult() != 7)
            return;
        engine.ExecuteCommand(sa::COMMAND_GET_OBJECT_COORDINATES, state.destroyObject, sa::tScriptOutput{0},
                              sa::tScriptOutput{1}, sa::tScriptOutput{2});
        engine.ExecuteCommand(sa::COMMAND_TASK_SHOOT_AT_COORD, ped, engine.GetFloatResult(0),
                              engine.GetFloatResult(1), engine.GetFloatResult(2),
                              state.burstDuration > 0 ? state.burstDuration : 1000);
    }

    void CPed::tScriptState::EndWaitPose(int actor)
    {
        if (!waitPose.empty())
        {
            using namespace sa::addr;
            auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(actor);
            auto clump = ped ? *reinterpret_cast<void**>(ped + EntityClump) : nullptr;
            if (clump)
            {
                const auto find = reinterpret_cast<tAssociationState*(__cdecl*)(void*, const char*)>(GetAssociation);
                if (auto assoc = find(clump, waitPose.c_str()))
                {
                    assoc->delta = -8.f;
                    assoc->flags |= CAnimBlendAssociation::REMOVE_ON_BLEND;
                }
            }
            waitPose.clear();
        }
        waitState = 0;
        waitUntil = 0;
        waitDuration = -1;
    }

    void CPed::ProcessCombat(CWorld& world, uint64_t now)
    {
        ProcessGrab(world, now);
        ProcessCollectives(world, now);
        auto& engine = world.m_ScriptEngine;
        auto& player = world.m_Player;
        // A control handoff can clear SA's queued weapon view while leaving the
        // ped mounted. Only reinstate the view SA chose for this live attachment.
        if (world.m_bHandedOff && player.m_nAttachedWeaponMode && m_Attached.contains(player.m_nActor) &&
            !*reinterpret_cast<const uint16_t*>(sa::addr::PlayerWeaponMode) && world.IsPedValid(player.m_nActor))
        {
            constexpr int sniperMode = 12;
            auto* ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(player.m_nActor);
            if (ped && *reinterpret_cast<void**>(ped + sa::addr::AttachedToOffset) &&
                *reinterpret_cast<const int*>(ped + sa::addr::PedState) == sniperMode)
                reinterpret_cast<void(__thiscall*)(void*, uint16_t, short, short)>(sa::addr::SetNewPlayerWeaponMode)(
                    reinterpret_cast<void*>(sa::addr::TheCamera), player.m_nAttachedWeaponMode, 0, 0);
        }
        // SLUS-21590 0x297BC8 and 0x298270. Two zeroes keep the default camera limits.
        if ((player.m_fAttachedPitchUp || player.m_fAttachedPitchDown || player.m_fInitialGunnerYaw) &&
            m_Attached.contains(player.m_nActor))
        {
            const auto index = *reinterpret_cast<const u8*>(sa::addr::ActiveCam);
            if (index < 3)
            {
                const auto offset = index * sa::addr::CamSize;
                const auto mode = *reinterpret_cast<const uint16_t*>(sa::addr::CameraMode + offset);
                constexpr uint16_t heliCannon = 45, aimAttached = 65;
                if (mode == heliCannon && player.m_fInitialGunnerYaw)
                {
                    *reinterpret_cast<float*>(sa::addr::CamHorizontalAngle + offset) = *player.m_fInitialGunnerYaw;
                    player.m_fInitialGunnerYaw.reset();
                }
                if ((mode == heliCannon || mode == aimAttached) &&
                    (player.m_fAttachedPitchUp || player.m_fAttachedPitchDown))
                {
                    auto& pitch = *reinterpret_cast<float*>(sa::addr::CamVerticalAngle + offset);
                    pitch = std::max(-player.m_fAttachedPitchDown, std::min(pitch, player.m_fAttachedPitchUp));
                }
            }
        }
        for (auto& member : m_AreaMembers)
        {
            if (!member.fleePoint && member.fleeTarget < 0)
                continue;
            if (!engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, member.ped))
                member = {};
            else if (!engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, member.ped))
            {
                if (member.fleePoint)
                {
                    const auto point = world.GetPosition(member.ped);
                    engine.ExecuteCommand(sa::COMMAND_TASK_SMART_FLEE_POINT, member.ped, point.x, point.y, point.z,
                                          60.f, -1);
                }
                else if (world.IsPedValid(member.fleeTarget))
                    engine.ExecuteCommand(sa::COMMAND_TASK_SMART_FLEE_CHAR, member.ped, member.fleeTarget,
                                          member.fleeAlways ? 9999.f : 60.f, member.fleeAlways ? -1 : 6000);
                member.fleePoint = member.fleeAlways = false;
                member.fleeTarget = -1;
            }
        }
        for (auto& [ped, state] : m_State)
        {
            // SA's FREEZE_CHAR_POSITION suppresses speed, but its ground
            // probe can still lift a stationary actor above the scripted mark.
            if (state.frozenHeight)
            {
                using namespace sa::addr;
                auto* actor = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(ped);
                if (!actor || !(*reinterpret_cast<unsigned*>(actor + PhysicalFlags) & PhysicalDontApplySpeed) ||
                    *reinterpret_cast<void**>(actor + AttachedToOffset) ||
                    engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
                    state.frozenHeight.reset();
                else
                {
                    auto* matrix = *reinterpret_cast<u8**>(actor + PlaceableMatrix);
                    auto& pos = *reinterpret_cast<CVector*>(matrix ? matrix + MatrixPosition : actor + SimplePosition);
                    if (pos.z != *state.frozenHeight)
                    {
                        pos.z = *state.frozenHeight;
                        reinterpret_cast<void(__thiscall*)(void*)>(UpdateRwMatrix)(actor);
                        reinterpret_cast<void(__thiscall*)(void*)>(UpdateRwFrame)(actor);
                    }
                }
            }
            if (world.IsVcs() && state.waitUntil && now >= state.waitUntil)
                state.EndWaitPose(ped);
            if (state.destroyObject >= 0)
                ProcessObjectAttack(world, ped, state);
            if (state.footprintBudget)
                state.ProcessFootprints(reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(ped), now);
            // LCS can lock a script-selected locomotion group across SA
            // weapon and task changes until SET_ANIM_GROUP_FOR_CHAR resets it.
            if (state.overrideMoveGroup >= 0 && CAnimManager::IsMoveGroupLoaded(state.overrideMoveGroup))
                if (auto actor = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(ped))
                    *reinterpret_cast<int*>(actor + sa::addr::PedAnimGroup) = state.overrideMoveGroup;
            if (state.streamedMoveGroup >= 0)
            {
                auto actor = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(ped);
                if (actor)
                {
                    const auto mask = world.m_CutsceneMgr.m_Animations.UpdateMoveClips(
                        *reinterpret_cast<void**>(actor + sa::addr::EntityClump), state.streamedMoveGroup,
                        *reinterpret_cast<int*>(actor + sa::addr::PedAnimGroup), world.IsLcs());
                    if (world.IsLcs() && (mask & ~state.moveClipMask))
                    {
                        state.moveClipMask |= mask;
                        world.m_Scripts.m_Log << "PED_MOVE actor=" << ped << " group=" << state.streamedMoveGroup
                                              << " slots=" << state.moveClipMask << "\n";
                    }
                }
            }
            if ((state.pedFlags[0] & (1ull << 33)) && ped != player.m_nActor && world.IsPedValid(ped) &&
                !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped) &&
                !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped))
            {
                if (auto actor = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(ped))
                    CheckGroundAhead(actor, world.GetPosition(ped));
            }
            // SLUS-21590 0x1F2038 clips the next XY step only when starting
            // inside the rectangle. 0439 reads the resulting boundary contact.
            constexpr uint64_t boundary = 1ull << 5;
            if (state.pedFlags[1] & (1ull << 62))
            {
                state.pedFlags[2] &= ~boundary;
                const auto dt = *reinterpret_cast<const float*>(sa::addr::TimeStep);
                if (dt > 0.f && world.IsPedValid(ped) && !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
                {
                    const auto at = world.GetPosition(ped);
                    const auto& lo = state.minArea;
                    const auto& hi = state.maxArea;
                    auto actor = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(ped);
                    if (actor && at.x >= lo.x && at.x <= hi.x && at.y >= lo.y && at.y <= hi.y)
                    {
                        auto& speed = *reinterpret_cast<CVector*>(actor + sa::addr::MoveSpeedOffset);
                        const auto next = at + speed * dt;
                        if (next.x <= lo.x || next.x >= hi.x || next.y <= lo.y || next.y >= hi.y)
                        {
                            speed.x = (std::clamp(next.x, lo.x, hi.x) - at.x) / dt;
                            speed.y = (std::clamp(next.y, lo.y, hi.y) - at.y) / dt;
                            state.pedFlags[2] |= boundary;
                        }
                    }
                }
            }
            // Any refreshed objective can displace SA's lethal damage event.
            // SLUS 0x412CC0 and 0x413660 check the resulting death state.
            // Keep the player on SA's own wasted / respawn path.
            if (ped != player.m_nActor && m_Peds.Contains(ped))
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
                    else if (!state.deathCheck)
                    {
                        state.goToTarget = state.attackTarget = -1;
                        state.deathCheck = now + 1000;
                    }
                    else if (now >= state.deathCheck)
                    {
                        state.deathCheck = now + 1000;
                        // Allow a second for normal damage handling. Only
                        // requeue CTaskComplexDie if health is still lethal
                        // and the engine never transitioned to DIE / DEAD.
                        if (!engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped))
                        {
                            // A persistent attack in the event-response slot
                            // outranks a script task, including 0223. Flush only
                            // that conflict, leaving normal death tasks alone.
                            using namespace sa::addr;
                            auto intel = *reinterpret_cast<u8* const*>(actor + PedIntelligence);
                            if (intel && reinterpret_cast<void*(__thiscall*)(void*, int)>(FindActiveTaskByType)(
                                             intel + IntelligenceTaskManager, TaskKillPedOnFoot))
                            {
                                engine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS_IMMEDIATELY, ped);
                                world.m_Scripts.m_Log << "PED interrupted lethal hit ped=" << ped << " ms=" << now << "\n";
                            }
                            engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEALTH, ped, 0);
                        }
                    }
                    continue;
                }
                state.deathCheck = 0;
                if (actor && (state.pedFlags[2] & (1ull << 35)))
                {
                    // SLUS 0x3F0AD4 clears the objective on ejection instead of
                    // ordering the rider back into the driver or passenger seat.
                    // Preserve SA's fall and recovery tasks. Only cancel pending
                    // script objectives on the transition into the knocked-off state.
                    const bool falling = (actor[sa::addr::PedCombatFlags] & sa::addr::PedKnockedOffBike) != 0;
                    if (falling && !state.knockedOff)
                    {
                        state.SetBoarding(ped, false);
                        state.ClearMovement();
                        state.followTask = state.goToTarget = -1;
                        state.suspendReentry = state.leader >= 0;
                        state.attackTarget = state.driveByTarget = state.driveByCar = state.driveByClip = -1;
                        state.burstEnd = state.nextAttack = state.driveByBurstEnd = state.driveByResume = 0;
                    }
                    state.knockedOff = falling;
                }
            }
            if (state.guardRadius >= 0.f && world.IsPedValid(ped) &&
                !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) &&
                !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
            {
                auto delta = world.GetPosition(ped) - state.destination;
                const bool inside = std::hypot(delta.x, delta.y) <= std::max(.5f, state.guardRadius);
                if (state.guardPending || state.guarding != inside)
                {
                    state.guardPending = false;
                    state.guarding = inside;
                    if (inside)
                        engine.ExecuteCommand(sa::COMMAND_TASK_STAND_STILL, ped, -1);
                    else
                        engine.ExecuteCommand(sa::COMMAND_TASK_FOLLOW_PATH_NODES_TO_COORD, ped,
                                              state.destination.x, state.destination.y, state.destination.z, 4, -1);
                }
            }
            if (state.formationTarget >= 0 && now >= state.nextFormation && world.IsPedValid(ped))
            {
                state.nextFormation = now + 250;
                ProcessFormation(world, ped, state);
            }
            if (state.routeId >= 0 && world.IsPedValid(ped))
                ProcessRoute(world, ped, state);
            if (state.seekingCoordinate && world.IsPedValid(ped) &&
                !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
                state.CheckArrival(world.GetPosition(ped));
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
                        state.driveByBurstEnd = state.driveByResume = 0;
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
                                          sa::tScriptOutput{0});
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
                        engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, who, sa::tScriptOutput{0});
                        return engine.GetResult();
                    };
                    int from = car(ped), to = car(leader);
                    if (state.suspendReentry)
                    {
                        if (to >= 0 && from < 0)
                            continue;
                        state.suspendReentry = false;
                    }
                    if (from == -1 && to != -1 && !CanReachCar(world, ped, to))
                        to = -1;
                    state.SetBoarding(ped, from == -1 && to != -1);
                    const auto task = from != -1 ? sa::COMMAND_TASK_LEAVE_CAR :
                                      to != -1 ? sa::COMMAND_TASK_ENTER_CAR_AS_PASSENGER : sa::COMMAND_TASK_GOTO_CHAR;
                    engine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, ped, int(task), sa::tScriptOutput{0});
                    if ((from == -1 || from != to) && engine.GetResult() == 7 &&
                        !(from == -1 && to == -1 && world.IsLcs() && SeekNearbyLeader(world, ped, state)))
                    {
                        if (from != -1)
                            engine.ExecuteCommand(task, ped, from);
                        else if (to != -1)
                            engine.ExecuteCommand(task, ped, to, -1, -1);
                        else
                            engine.ExecuteCommand(task, ped, leader, -1, world.IsLcs() ? 2.f : 1.6f);
                        state.followTask = int(task);
                    }
                }
            }
            int target = state.attackTarget;
            const bool attached = world.IsVcs() && ped != player.m_nActor && m_Attached.contains(ped);
            if (target < 0 || (!attached && !state.nextAttack && state.burstDuration <= 0 && state.attackInterval <= 0))
                continue;
            if (!IsValid(engine, player, ped) || !IsValid(engine, player, target) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, target))
            {
                state.attackTarget = -1;
                continue;
            }
            if (attached)
            {
                using namespace sa::addr;
                const auto actor = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(ped);
                if (!actor || !*reinterpret_cast<void**>(actor + AttachedToOffset) || actor[PedActiveWeaponSlot] >= 13)
                    continue;
                const auto slot = actor[PedActiveWeaponSlot];
                const auto type = *reinterpret_cast<const int*>(actor + PedWeapons + slot * WeaponSize);
                const auto& models = world.m_ModelInfo;
                const auto source = models.WeaponSource(ped, type, slot);
                const auto config = models.m_SourceWeapons.find(source);
                if (config == models.m_SourceWeapons.end() || config->second.fire != 1)
                    continue;
                const auto at = world.GetPosition(target);
                if ((at - world.GetPosition(ped)).GetLength() > config->second.range || now < state.nextAttack)
                    continue;
                if (state.burstEnd && now >= state.burstEnd)
                {
                    state.burstEnd = 0;
                    state.nextAttack = now + (state.attackInterval > 0 ? CombatDuration(state.attackInterval) : 500);
                    continue;
                }
                if (!state.burstEnd)
                    state.burstEnd = now + (state.burstDuration > 0 ? CombatDuration(state.burstDuration)
                                                                 : 500 + std::rand() % 500);
                // SA still resolves the shot, line of sight, dispersion,
                // ammunition and hit damage at the current weapon cadence.
                CWeapon::FireAtEntity(models, ped, actor, false, target, at);
                continue;
            }
            // 03D6 sets the shoot timer. 03D7 counts from the end of that
            // burst. Let the native kill task pursue and aim until it fires.
            auto active = state.nextAttack ? sa::COMMAND_TASK_AIM_GUN_AT_CHAR : sa::COMMAND_TASK_KILL_CHAR_ON_FOOT;
            engine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, ped, int(active), sa::tScriptOutput{0});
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

    bool CPed::IsValid(sa::CScriptEngine& sa, const CPlayerPed& user, int h) const
    {
        return (m_Peds.Contains(h) || (user.m_bSpawned && h == user.m_nActor)) &&
               sa.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, h);
    }
} // namespace stories
