#include "Entities/Vehicle.h"
#include "World/World.h"
namespace vcs
{
    bool CVehicle::IsValid(CScriptEngine& sa, int h) const
    {
        return m_Cars.Contains(h) && sa.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, h);
    }

    void CVehicle::Process(CWorld& world, unsigned dt)
    {
        // SA stores per-frame contacts. 03A4 consumes the latest vehicle hit
        // once, even if the VCS thread was asleep on the collision frame.
        for (auto [handle, owner] : m_Cars.Entries())
        {
            auto car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(handle);
            if (!car)
            {
                m_LastCollision.erase(handle);
                continue;
            }
            if (*reinterpret_cast<uint16_t*>(car + sa::addr::EntityModelOffset) == 530)
                world.m_Objects.ProcessForklift(world.m_ScriptEngine, car);
            auto hits = reinterpret_cast<u8**>(car + sa::addr::CollidedEntitiesOffset);
            for (int i = 0; i < std::min<int>(car[sa::addr::NumCollidedOffset], 6); ++i)
            {
                auto entity = hits[i];
                if (!entity || (entity[sa::addr::EntityTypeOffset] & 7) != 2)
                    continue;
                const auto ref = reinterpret_cast<int(__cdecl*)(void*)>(sa::addr::GetVehicleRef)(entity);
                if (ref > 0 && ref != handle)
                    m_LastCollision[handle] = ref;
            }
        }
        for (auto& [h, path] : m_Routes)
        {
            if ((!path.moving && !path.ownsForwardAction) || !world.IsVehicleValid(h))
                continue;
            auto entity = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h);
            if (!entity)
                continue;
            const auto action = entity[sa::addr::VehicleTempAction];
            constexpr int goForward = 9; // SA TEMPACT_GOFORWARD
            if (action && !(path.ownsForwardAction && action == goForward))
            {
                // Braking, reversing and swerving are physical actions. Do not
                // advance a virtual car through a roadblock during the action.
                path.ownsForwardAction = false;
                path.here = world.GetPosition(h, true);
                world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_SPEED, h, tScriptOutput{0});
                path.speed = world.m_ScriptEngine.GetFloatResult(0);
                continue;
            }
            const bool wasMoving = path.moving;
            const bool routed = !path.nodes.empty();
            auto& velocity = *reinterpret_cast<CVector*>(entity + sa::addr::MoveSpeedOffset);
            if (routed)
            {
                // Steer from the measured position. A collision must not let
                // a virtual waypoint advance ahead of the physical car.
                path.here = world.GetPosition(h, true);
                path.speed = std::min(path.speed, std::hypot(velocity.x, velocity.y) * 50.f + .6f);
                while (path.next < path.nodes.size())
                {
                    auto offset = path.nodes[path.next] - path.here;
                    if (std::hypot(offset.x, offset.y) > std::clamp(path.speed * .35f, 3.f, 6.f))
                        break;
                    ++path.next;
                }
            }
            // Keep advancing the original node list for script queries, even
            // when steering straight towards the destination in the same lane.
            auto delta = (!path.straight && path.next < path.nodes.size() ? path.nodes[path.next] : path.to) -
                         path.here;
            if (routed)
                delta.z = 0.f;
            // Look ahead through short junction edges. At a sharp turn the
            // next waypoint may only be a few metres past the corner.
            float cruise = path.cruise;
            float ahead = std::hypot(delta.x, delta.y);
            for (size_t i = path.next; !path.straight && i < path.nodes.size() && ahead < 60.f; ++i)
            {
                const auto edge = (i + 1 < path.nodes.size() ? path.nodes[i + 1] : path.to) - path.nodes[i];
                const float length = std::hypot(edge.x, edge.y);
                const float dot = delta.x * edge.x + delta.y * edge.y;
                if (length > .1f && dot < .8f * length * std::hypot(delta.x, delta.y))
                {
                    // 6 m/s^2 approach braking, leaving room to steer.
                    cruise = std::min(cruise, std::sqrt(36.f + 12.f * std::max(0.f, ahead - 5.f)));
                    break;
                }
                ahead += length;
            }
            path.speed += std::clamp(cruise - path.speed, -.006f * dt, .003f * dt);
            float d = delta.GetLength(), step = dt * path.speed * .001f;
            if (!wasMoving || d <= step || d < (routed ? 1.f : .001f))
            {
                if (wasMoving && !path.straight && path.next < path.nodes.size())
                    path.here = path.nodes[path.next++];
                else
                {
                    if (wasMoving)
                        path.here = path.to;
                    path.moving = false;
                }
            }
            else if (!routed)
                path.here = path.here + delta * (step / d);
            // 004A is a driving target, including on hills. Interpolating
            // target Z and teleporting the vehicle every frame disables wheel
            // rotation and makes the chassis float above the actual road.
            // Guide horizontal speed only. SA owns suspension, Z and pitch.
            // SA's MISSION_NONE applies the handbrake even to a moving car.
            // Give the driver a short forward action only while the route owns
            // movement. Never replace a different temporary action from SCM.
            bool drive = path.moving && path.speed > 0.f && !entity[sa::addr::VehicleCarMission] &&
                         *reinterpret_cast<const int*>(entity + sa::addr::VehicleType) == 0;
            if (action != goForward)
                path.ownsForwardAction = false;
            if (drive && !action)
            {
                world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_TEMP_ACTION, h, goForward, 250);
                path.ownsForwardAction = true;
            }
            else if (!drive && path.ownsForwardAction)
            {
                world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_TEMP_ACTION, h, 0, 0);
                path.ownsForwardAction = false;
            }
            if (!wasMoving)
                continue;
            const auto error = routed ? CVector{} : path.here - world.GetPosition(h, true);
            auto forward = path.moving && d > .001f ? delta * (path.speed / d) : CVector{};
            velocity.x = (forward.x + std::clamp(error.x * 5.f, -3.f, 3.f)) * .02f;
            velocity.y = (forward.y + std::clamp(error.y * 5.f, -3.f, 3.f)) * .02f;
            // Bound yaw as well as lateral drift. The next script command
            // may position a passenger relative to the rear of the vehicle.
            auto matrix = *reinterpret_cast<const u8**>(entity + 0x14);
            if (matrix && std::hypot(delta.x, delta.y) > .001f)
            {
                auto front = *reinterpret_cast<const CVector*>(matrix + 0x10);
                // Steer towards the correction. Forcing transverse velocity
                // directly into the tyres produces slip on short physics steps.
                float length = std::hypot(front.x, front.y);
                if (drive && length > .01f)
                {
                    float speed = std::hypot(velocity.x, velocity.y);
                    if (speed > .001f)
                    {
                        delta = velocity;
                        velocity.x = front.x * speed / length;
                        velocity.y = front.y * speed / length;
                    }
                }
                float yaw =
                    std::atan2(front.x * delta.y - front.y * delta.x, front.x * delta.x + front.y * delta.y);
                if (routed && std::abs(yaw) > .3f)
                {
                    // Reduce drive speed at tight corners, leaving suspension
                    // and contact impulses on the vertical axis to SA.
                    const float factor = std::clamp(1.f - std::abs(yaw) * .55f, .25f, 1.f);
                    velocity.x *= factor;
                    velocity.y *= factor;
                }
                reinterpret_cast<CVector*>(entity + sa::addr::TurnSpeedOffset)->z =
                    std::clamp(.16f * yaw, -.03f, .03f);
            }
        }
    }
} // namespace vcs
