#include "Entities/Boat.h"
#include "Animation/AnimBlendAssociation.h"
#include "World/World.h"

namespace stories
{
    namespace
    {
        // LCS PlayerInfo ranks all nearby vehicles before considering a boat.
        // SetEnterCar then seats the driver immediately. SA's enter-boat task
        // only handles a ped already standing on the hull.
        bool TryBoardLibertyBoat(CWorld& world)
        {
            using namespace sa::addr;
            auto& engine = world.m_ScriptEngine;
            const int player = world.m_Player.m_nActor;
            if (!world.m_bControlReady || !world.m_Player.m_bSpawned || world.m_CutsceneMgr.m_bPlaying ||
                *reinterpret_cast<bool*>(MenuActive) ||
                !reinterpret_cast<bool(__thiscall*)(void*)>(ExitVehicleJustDown)(reinterpret_cast<void*>(PadState)) ||
                !world.IsPedValid(player) || !engine.ExecuteCommand(sa::COMMAND_IS_PLAYER_CONTROL_ON, world.m_Player.m_nPlayer) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, player) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, player) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CHAR_GETTING_IN_TO_A_CAR, player))
                return false;
            const auto pool = *reinterpret_cast<u8**>(VehiclePool);
            if (!pool)
                return false;
            const auto flags = *reinterpret_cast<const u8**>(pool + PoolFlags);
            const auto count = *reinterpret_cast<const unsigned*>(pool + PoolCapacity);
            const auto origin = world.GetPosition(player);
            engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEADING, player, sa::tScriptOutput{0});
            const float heading = engine.GetFloatResult(0);
            int target = -1;
            float best = 0.f;
            for (unsigned i = 0; flags && count <= 65535 && i < count; ++i)
            {
                if (flags[i] & 0x80)
                    continue;
                const int handle = int(i << 8) | flags[i];
                const auto vehicle = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
                if (!vehicle || !(vehicle[EntityFlagsOffset] & EntityUsesCollision))
                    continue;
                const auto matrix = *reinterpret_cast<const u8* const*>(vehicle + PlaceableMatrix);
                const auto type = *reinterpret_cast<const int*>(vehicle + VehicleType);
                if (!matrix || type == 6 || (type != 9 && reinterpret_cast<const CVector*>(matrix + MatrixUp)->z <= .3f))
                    continue;
                const auto offset = *reinterpret_cast<const CVector*>(matrix + MatrixPosition) - origin;
                CVector centre{};
                reinterpret_cast<void(__thiscall*)(void*, CVector&)>(GetBoundCentre)(vehicle, centre);
                const auto delta = origin - centre;
                if (std::abs(delta.z) >= 2.f && !(type == 0 && delta.z > 0.f && delta.z < 4.f))
                    continue;
                const float turn = std::remainder(offset.Heading() - heading, 360.f);
                const float score = (1.f - std::abs(turn) / 360.f) * (10.f - std::hypot(delta.x, delta.y));
                if (!(score > best) || engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, handle))
                    continue;
                best = score;
                target = handle;
            }
            if (target < 0)
                return false;
            const auto boat = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(target);
            if (!CBoat::IsBoat(boat) || *reinterpret_cast<void**>(boat + VehicleDriver))
                return false;
            engine.ExecuteCommand(sa::COMMAND_GET_CAR_DOOR_LOCK_STATUS, target, sa::tScriptOutput{0});
            if (unsigned(engine.GetResult()) > 1)
                return false;
            engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, player, target);
            const bool seated = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_SITTING_IN_CAR, player, target);
            world.m_Scripts.m_Log << "BOAT board lcs=1 handle=" << target << " score=" << best << " seated=" << seated
                                  << std::endl;
            return seated;
        }

        void* RiderHierarchy(const char* name)
        {
            using namespace sa::addr;
            auto block = reinterpret_cast<u8*(__cdecl*)(const char*)>(GetAnimationBlock)("vcposes");
            if (!block || !block[AnimBlockLoaded])
                return nullptr;
            return reinterpret_cast<void*(__cdecl*)(const char*, void*)>(GetAnimation)(name, block);
        }

        bool Riding(const u8* jet, const u8* ped)
        {
            return ped && CBoat::IsBoat(jet) &&
                   *reinterpret_cast<const u8* const*>(jet + sa::addr::VehicleDriver) == ped;
        }

        void UpdateRider(CWorld& world)
        {
            using namespace sa::addr;
            auto& state = world.m_Vehicles.m_Rider;
            // Also cover riders seated by the native boat task or SCM.
            if (!state.handle && world.IsVcs() && world.m_bHandedOff && world.m_Player.m_bSpawned &&
                !world.m_CutsceneMgr.m_bPlaying)
            {
                auto& engine = world.m_ScriptEngine;
                const int actor = world.m_Player.m_nActor;
                if (!world.IsPedValid(actor) || !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor))
                    return;
                engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, actor, sa::tScriptOutput{0});
                const int handle = engine.GetResult();
                const auto jet = reinterpret_cast<const u8*(__cdecl*)(int)>(GetVehicle)(handle);
                if (!Riding(jet, *reinterpret_cast<u8**>(PlayerPed)))
                    return;
                const auto model = *reinterpret_cast<const uint16_t*>(jet + EntityModelOffset);
                const auto& models = world.m_ModelInfo;
                const auto config = models.m_Vehicles.find(model);
                if (config == models.m_Vehicles.end() || eChassis(config->second.chassis) != eChassis::JetSki ||
                    !models.m_Elements.Source({eElement::Vehicle, handle}, model))
                    return;
                if (!engine.ExecuteCommand(sa::COMMAND_HAS_ANIMATION_LOADED, "vcposes"))
                {
                    engine.ExecuteCommand(sa::COMMAND_REQUEST_ANIMATION, "vcposes");
                    return;
                }
                state = {handle, *reinterpret_cast<unsigned*>(TimeInMilliseconds) - 1800, 0, false};
            }
            if (!state.handle)
                return;
            auto ped = *reinterpret_cast<u8**>(PlayerPed);
            auto clump = ped ? *reinterpret_cast<void**>(ped + EntityClump) : nullptr;
            const auto jet = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(state.handle);
            const bool riding = clump && Riding(jet, ped) && !world.m_CutsceneMgr.m_bPlaying;
            if (!clump)
            {
                state = {};
                return;
            }
            const auto& animations = world.m_CutsceneMgr.m_Animations;
            const auto find = reinterpret_cast<tAssociationState*(__cdecl*)(void*, const char*)>(GetAssociation);
            using Axis = int16_t(__thiscall*)(void*);
            const float input = riding ? reinterpret_cast<Axis>(SteeringLeftRight)(reinterpret_cast<void*>(PadState)) /
                                             128.f : 0.f;
            const auto now = *reinterpret_cast<unsigned*>(TimeInMilliseconds);
            const auto mount = state.right ? "js_on_r" : "js_on_l";
            const auto exit = state.right ? "js_off_r" : "js_off_l";
            const bool mounting = riding && now - state.mounted < 1800 && RiderHierarchy(mount);
            const int pose = state.leaving ? 212 : mounting ? 208 : input > .025f ? 190 : input < -.025f ? 189 : 187;
            for (int id : {187, 189, 190, 208, 212})
            {
                const auto motion = animations.Find(3, id);
                if (!motion)
                    continue;
                const char* name = id == 208 ? mount : id == 212 ? exit : motion->clip.c_str();
                auto assoc = find(clump, name);
                if (!riding || id != pose)
                {
                    if (assoc)
                    {
                        assoc->delta = -16.f;
                        assoc->flags |= CAnimBlendAssociation::REMOVE_ON_BLEND;
                    }
                    continue;
                }
                if (!assoc)
                {
                    auto clip = RiderHierarchy(name);
                    if (!clip)
                        continue;
                    assoc = reinterpret_cast<tAssociationState*(__cdecl*)(void*, void*, int)>(AddHierarchyAnimation)(
                        clump, clip, CAnimBlendAssociation::PARTIAL);
                    if (!assoc)
                        continue;
                    world.m_Scripts.m_Log << "BOAT rider=" << motion->name << " clip=" << name << "\n" << std::flush;
                }
                assoc->amount = 1.f;
                // Let SA advance the sequence on its own clock. Repeated
                // SetCurrentTime resets compressed tracks to their first key.
                assoc->delta = 0.f;
                assoc->speed = 1.f;
            }
            if (!riding)
                state = {};
        }
    } // namespace

    void CBoat::FilterRiderInput(CWorld& world)
    {
        using namespace sa::addr;
        auto& state = world.m_Vehicles.m_Rider;
        auto jet = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(state.handle);
        if (!Riding(jet, *reinterpret_cast<u8**>(PlayerPed)) || world.m_CutsceneMgr.m_bPlaying ||
            *reinterpret_cast<bool*>(MenuActive) || *reinterpret_cast<unsigned short*>(ControlsDisabled))
        {
            state.leaving = 0;
            return;
        }
        const auto now = *reinterpret_cast<unsigned*>(TimeInMilliseconds);
        auto pad = reinterpret_cast<short*>(PadState);
        const unsigned button = *reinterpret_cast<short*>(ControllerMode) == 2 ? PadLeftShoulder : PadTriangle;
        // Let SA own emergency bailouts. Only delay a normal dismount on water.
        if (!state.leaving && IsInWater(jet) && now - state.mounted >= 1800 &&
            reinterpret_cast<bool(__thiscall*)(void*)>(ExitVehicleJustDown)(pad) &&
            reinterpret_cast<const CVector*>(jet + MoveSpeedOffset)->GetLength() < .12f &&
            RiderHierarchy(state.right ? "js_off_r" : "js_off_l"))
            state.leaving = now;
        if (state.leaving)
        {
            pad[button] = now - state.leaving >= 1180 ? 255 : 0;
            if (pad[button])
                state.leaving = 0;
        }
    }

    bool CBoat::TryBoard(CWorld& world)
    {
        using namespace sa::addr;
        auto& engine = world.m_ScriptEngine;
        const int player = world.m_Player.m_nActor;
        if (world.IsLcs())
            return TryBoardLibertyBoat(world);
        UpdateRider(world);
        if (!world.IsVcs() || !world.m_bHandedOff || !world.m_Player.m_bSpawned ||
            world.m_CutsceneMgr.m_bPlaying || *reinterpret_cast<bool*>(MenuActive) ||
            !reinterpret_cast<bool(__thiscall*)(void*)>(ExitVehicleJustDown)(reinterpret_cast<void*>(PadState)) ||
            !world.IsPedValid(player) || engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, player) ||
            !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_SWIMMING, player))
            return false;

        // SA's EnterBoatAsDriver task requires the ped to stand on the hull.
        // A swimmer beside a low JetSki can reach the saddle directly.
        const auto origin = world.GetPosition(player);
        const auto pool = *reinterpret_cast<u8**>(VehiclePool);
        if (!pool)
            return false;
        const auto flags = *reinterpret_cast<const u8**>(pool + PoolFlags);
        const auto count = *reinterpret_cast<const unsigned*>(pool + PoolCapacity);
        int target = -1;
        float distance = 2.3f;
        for (unsigned i = 0; flags && count <= 65535 && i < count; ++i)
        {
            if (flags[i] & 0x80)
                continue;
            const int handle = int(i << 8) | flags[i];
            const auto vehicle = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
            if (!IsBoat(vehicle) || *reinterpret_cast<void**>(vehicle + VehicleDriver))
                continue;
            const int model = *reinterpret_cast<const uint16_t*>(vehicle + EntityModelOffset);
            const auto& models = world.m_ModelInfo;
            const auto config = models.m_Vehicles.find(model);
            if (config == models.m_Vehicles.end() || eChassis(config->second.chassis) != eChassis::JetSki ||
                !models.m_Elements.Source({eElement::Vehicle, handle}, model))
                continue;
            const auto delta = world.GetPosition(handle, true) - origin;
            const float range = delta.GetLength();
            if (!(range < distance) || std::abs(delta.z) > 1.45f ||
                engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, handle) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CAR_UPSIDEDOWN, handle) ||
                !engine.ExecuteCommand(sa::COMMAND_IS_CAR_IN_WATER, handle))
                continue;
            engine.ExecuteCommand(sa::COMMAND_GET_CAR_DOOR_LOCK_STATUS, handle, sa::tScriptOutput{0});
            if (unsigned(engine.GetResult()) > 1)
                continue;
            engine.ExecuteCommand(sa::COMMAND_GET_CAR_SPEED, handle, sa::tScriptOutput{0});
            if (std::abs(engine.GetFloatResult(0)) > 3.f)
                continue;
            target = handle;
            distance = range;
        }
        if (target < 0)
            return false;
        if (!engine.ExecuteCommand(sa::COMMAND_HAS_ANIMATION_LOADED, "vcposes"))
        {
            engine.ExecuteCommand(sa::COMMAND_REQUEST_ANIMATION, "vcposes");
            engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
        }
        const auto jet = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(target);
        if (!jet)
            return false;
        const auto matrix = *reinterpret_cast<const u8* const*>(jet + PlaceableMatrix);
        if (!matrix)
            return false;
        const auto right = *reinterpret_cast<const CVector*>(matrix);
        const auto offset = origin - *reinterpret_cast<const CVector*>(matrix + MatrixPosition);
        const bool fromRight = right.x * offset.x + right.y * offset.y >= 0.f;
        engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, player, target);
        const bool seated = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_SITTING_IN_CAR, player, target);
        world.m_Scripts.m_Log << "BOAT board swimmer=1 handle=" << target << " range=" << distance
                              << " seated=" << seated << "\n" << std::flush;
        if (seated)
            world.m_Vehicles.m_Rider = {target, *reinterpret_cast<unsigned*>(TimeInMilliseconds), 0, fromRight};
        return seated;
    }
} // namespace stories
