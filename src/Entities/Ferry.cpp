#include "Entities/Ferry.h"
#include "Core/GameResources.h"
#include "Entities/Boat.h"
#include "Platform/SA/VehicleAudio.h"
#include "World/World.h"

namespace stories
{
    namespace
    {
        bool OnDeck(CVector p)
        {
            return std::abs(p.x) < 5.3f && std::abs(p.y) < 21.f && p.z >= 2.4f && p.z < 5.5f;
        }
    }

    void CFerry::Load(std::istream& input)
    {
        for (auto& p : m_Spaces)
            Require(bool(input >> p.x >> p.y >> p.z), "Invalid ferry loading points");
        std::ifstream ferry(ResourcePath("FERRY"));
        m_Route.Load(ferry, 2);
    }

    void CFerry::EnableFerryPath(int path, CWorld& world)
    {
        Require(path == 0 && !m_Route.m_Nodes.empty(), "LCS ferry requires installed transit data");
        if (!m_bEnabled)
        {
            m_bEnabled = true;
            Process(world, 0);
        }
    }

    void CFerry::DisableFerryPath(int path, CWorld& world)
    {
        Require(path == 0, "Invalid ferry path");
        if (!m_bEnabled)
            return;
        for (auto& boat : m_Boats)
        {
            Release(world, boat);
            CVehicleAudio::ReleaseFerry(boat.handle);
            if (sa::CTransit::IsModel(boat.handle, m_nModel))
                m_Collision.SetDeck(boat.handle, false);
            sa::CTransit::Destroy(world, boat.handle, m_nModel);
            boat = {};
        }
        if (m_nModel)
            world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, m_nModel);
        m_nClock = m_nModel = 0;
        m_bEnabled = m_bDisabled = m_bDeck = false;
    }

    bool CFerry::Supports(int vehicle) const
    {
        if (!m_bEnabled)
            return false;
        const auto carrier = sa::CTransit::Attached(vehicle);
        for (const auto& boat : m_Boats)
            if (carrier && carrier == boat.handle && sa::CTransit::IsModel(carrier, m_nModel))
                return OnDeck(boat.pose.ToLocal(sa::CTransit::Pose(vehicle).position));
        return false;
    }

    int CFerry::Closest(CVector at) const
    {
        float best = 300.f;
        int result = -1;
        for (unsigned i = 0; i < m_Boats.size(); ++i)
        {
            const auto& boat = m_Boats[i];
            const auto d = boat.pose.position - at;
            const float distance = std::hypot(d.x, d.y);
            if (distance < best && sa::CTransit::IsModel(boat.handle, m_nModel))
            {
                best = distance;
                result = boat.docked ? int(i) : -1;
            }
        }
        return result;
    }

    CVector CFerry::BoardingSpace(int id, int use, int style, int position) const
    {
        Require(m_bEnabled && unsigned(use) < 2 && unsigned(style) < 2 && (!use || unsigned(position) < 4),
                "Invalid ferry boarding space");
        auto point = m_Spaces[use ? 1 + position : 0];
        if (style != (id & 1))
            point = {-point.x, -point.y, point.z};
        return m_Boats.at(id).pose.ToWorld(point);
    }

    void CFerry::SetDoor(int id, bool open, CVector player)
    {
        auto& boat = m_Boats.at(id);
        if (open)
            boat.front = boat.pose.ToLocal(player).y >= 0;
        if (boat.opening != open)
            boat.gate = 1;
        boat.opening = open;
    }

    void CFerry::FinishDoor(int id)
    {
        auto& boat = m_Boats.at(id);
        if (boat.door != float(boat.opening))
            boat.gate = 2;
        boat.door = boat.opening ? 1.f : 0.f;
    }

    void CFerry::Skip(int id)
    {
        Require(m_bEnabled && unsigned(id) < m_Boats.size(), "Invalid ferry trip");
        const auto shift = unsigned(id) * Period / 2;
        const auto now = (m_nClock + shift) % Period;
        const auto first = m_Route.StopTime(0, Period), last = m_Route.StopTime(1, Period);
        const auto next = (now < first || now >= last) ? first : last;
        m_nClock = (next + Period - shift) % Period;
    }

    void CFerry::Secure(CWorld& world, tBoat& boat)
    {
        for (int handle : sa::CTransit::RoadVehicles())
        {
            const auto pose = sa::CTransit::Pose(handle);
            const auto local = boat.pose.ToLocal(pose.position);
            if (!OnDeck(local))
                continue;
            world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_ATTACH_CAR_TO_CAR, handle, boat.handle,
                local.x, local.y, local.z, 0.f, 0.f, pose.forward.Heading() - boat.pose.forward.Heading());
            if (sa::CTransit::Attached(handle) == boat.handle)
                boat.cargo.push_back(handle);
        }
        world.m_Scripts.m_Log << "FERRY depart handle=" << boat.handle << " vehicles=" << boat.cargo.size() << std::endl;
    }

    void CFerry::Release(CWorld& world, tBoat& boat)
    {
        for (auto car : boat.cargo)
            if (sa::CTransit::Attached(car) == boat.handle)
                world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_DETACH_CAR, car, 0.f, 0.f, 0.f, 1);
        boat.cargo.clear();
    }

    void CFerry::Process(CWorld& world, unsigned dt)
    {
        if (!m_bEnabled)
            return;
        if (!m_nModel)
            m_nModel = sa::CTransit::Load(world, eChassis::Ferry);
        auto& engine = world.m_ScriptEngine;
        const int ped = world.m_Player.m_nActor;
        if (!m_bDisabled)
            m_nClock = (m_nClock + dt) % Period;
        bool deck = m_bDeck;
        const bool onFoot = world.m_Player.m_bSpawned && world.IsPedValid(ped) &&
                            !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped);
        // Snapshot both berths before a skip. The second boat moves away
        // from exactly the point to which the first boat transports us.
        const auto observer = world.m_Player.m_bSpawned && world.IsPedValid(ped) ? world.GetPosition(ped) : CVector{};
        for (const auto& b : m_Boats)
            deck |= b.opening || b.door > 0 || !b.cargo.empty();
        for (unsigned i = 0; i < m_Boats.size(); ++i)
        {
            auto& boat = m_Boats[i];
            const auto sample = m_Route.Sample(m_nClock + i * Period / 2, Period);
            const auto rear = m_Route.Point(sample.distance);
            const auto front = m_Route.Point(sample.distance + 20);
            const auto direction = front - rear;
            const auto tangent = direction * (1.f / direction.GetLength());
            const auto position = (front + rear) * .5f;
            // These are double-ended boats. Keep each bow facing the same
            // shore when the path doubles back at a terminal.
            const sa::tPose pose{position, (tangent.x < 0) != bool(i) ? tangent * -1 : tangent};
            const bool created = !sa::CTransit::IsModel(boat.handle, m_nModel);
            if (created)
            {
                engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, m_nModel, position.x, position.y, position.z,
                                      sa::tScriptOutput{0});
                boat.handle = engine.GetResult();
                Require(sa::CTransit::IsModel(boat.handle, m_nModel), "Could not create ferry");
                world.m_ModelInfo.m_Elements.Bind({eElement::Vehicle, boat.handle},
                                                  world.m_ModelInfo.m_VehicleSources.at(m_nModel), m_nModel);
                engine.ExecuteCommand(sa::COMMAND_LOCK_CAR_DOORS, boat.handle, 2);
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_PROOFS, boat.handle, 1, 1, 1, 1, 1);
                boat.pose = pose;
                world.m_Scripts.m_Log << "FERRY create model=" << m_nModel << " handle=" << boat.handle << std::endl;
            }
            const bool jump = (position - boat.pose.position).GetLength() > 5.f;
            if (boat.docked && (!sample.stopped || jump))
                Secure(world, boat);
            const auto passenger = boat.pose.ToLocal(observer);
            const bool walking = onFoot && OnDeck(passenger);
            // A script skip is discontinuous. SA would treat a 400 m change
            // in the attachment transform as a single frame of acceleration.
            // Release and rebase the cargo before the next physics step.
            const auto previous = boat.pose;
            std::vector<std::pair<int, CVector>> rebased;
            if (jump && !boat.cargo.empty())
            {
                for (const auto car : boat.cargo)
                    if (sa::CTransit::Attached(car) == boat.handle)
                        rebased.emplace_back(car, previous.ToLocal(sa::CTransit::Pose(car).position));
                Release(world, boat);
            }
            const bool arrived = !created && sample.stopped && (!boat.docked || jump);
            boat.pose = pose;
            boat.docked = sample.stopped;
            deck |= walking || !boat.cargo.empty();
            sa::CTransit::Move(boat.handle, pose, tangent * (m_bDisabled ? 0 : sample.speed));
            // The ferry is moved after SA's normal attachment pass. Reapply
            // its new heading before rendering the deck and its passengers.
            for (int car : boat.cargo)
                sa::CTransit::PositionCargo(car, boat.handle);
            for (const auto& [car, offset] : rebased)
            {
                const auto p = pose.ToWorld(offset);
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES_NO_OFFSET, car, p.x, p.y, p.z);
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, car, 0.f);
            }
            if (walking)
            {
                const auto p = pose.ToWorld(passenger);
                if (jump)
                    world.PlaceDeep(CWorld::NativeEntity::Ped, ped, p, false);
                else
                    sa::CTransit::CarryPlayer(p - observer, pose.position.z + 2.8f);
            }
            const float speed = m_bDisabled || jump ? 0.f : std::abs(sample.speed);
            const auto delta = observer - position;
            if (speed > 2.5f && delta.GetLength() < 250.f)
            {
                boat.wakeDistance += speed * dt * .001f;
                if (boat.wakeDistance >= .33f)
                {
                    boat.wakeDistance = std::fmod(boat.wakeDistance, .33f);
                    if (CBoat::FerryWake(sa::CTransit::Vehicle(boat.handle), tangent.x * pose.forward.x < 0,
                                        speed * .02f))
                        ++boat.wakes;
                }
            }
            if (arrived)
            {
                world.m_Scripts.m_Log << "FERRY arrival id=" << i << " wakes=" << boat.wakes << std::endl;
                boat.wakes = 0;
            }
            const float oldDoor = boat.door;
            boat.door = std::clamp(boat.door + (boat.opening ? 1.f : -1.f) * dt / 1000.f, 0.f, 1.f);
            if (oldDoor != boat.door && boat.door == float(boat.opening))
                boat.gate = 2;
            // A skip changes both berths before SA updates the listener.
            // Resolve the audible arrival against the next camera position.
            const bool horn = std::exchange(boat.pendingHorn, arrived && jump) || (arrived && !jump);
            CVehicleAudio::Ferry(boat.handle, i, speed > .01f, horn, std::exchange(boat.gate, 0));
            sa::CTransit::Lights(boat.handle, world.m_apCoronaTextures[1], true, true);
            sa::CTransit::SetRamp(boat.handle, true, boat.front ? boat.door : 0.f);
            sa::CTransit::SetRamp(boat.handle, false, boat.front ? 0.f : boat.door);
            if (boat.docked && !boat.cargo.empty() && !jump)
                Release(world, boat);
        }
        m_Collision.SetDeck(m_Boats.front().handle, deck);
    }
}
