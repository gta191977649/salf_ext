#include "Entities/Train.h"
#include "World/World.h"

namespace stories
{
    void CTrain::Load(std::istream& input)
    {
        for (unsigned i = 0; i < m_Lines.size(); ++i)
        {
            auto& line = m_Lines[i];
            line.route.Load(input, 3 + i);
            line.period = 0x20000u << i;
        }
    }

    void CTrain::Process(CWorld& world, unsigned dt)
    {
        if (!m_Lines.front().period || !world.m_bControlReady)
            return;
        if (!m_nModel)
        {
            m_nModel = sa::CTransit::Load(world, eChassis::Train);
            world.m_Scripts.m_Log << "RAIL mount model=" << m_nModel << std::endl;
            for (unsigned i = 0; i < m_Lines.size(); ++i)
                m_Lines[i].track.Mount(i, m_Lines[i].route);
        }
        for (auto& line : m_Lines)
        {
            line.clock = (line.clock + dt) % line.period;
            for (unsigned i = 0; i < line.period / 32768; ++i)
            {
                const auto state = line.route.Sample(line.clock + (i / 2) * 65536, line.period);
                const float d = line.route.Wrap(state.distance - (i & 1) * 20.f);
                auto& handle = line.cars[i];
                if (!sa::CTransit::IsModel(handle, m_nModel))
                {
                    handle = line.track.Create(world, m_nModel, d);
                    world.m_Scripts.m_Log << "RAIL carriage=" << handle << " rail=" << line.period
                                          << " distance=" << d << std::endl;
                }
                line.track.Advance(handle, d, state.speed, state.stopped, state.door);
                sa::CTransit::Lights(handle, world.m_apCoronaTextures[1], !(i & 1), i & 1);
            }
        }
        if (m_nPassengerCar && (!sa::CTransit::IsModel(m_nPassengerCar, m_nModel) ||
            !world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, world.m_Player.m_nActor, m_nPassengerCar)))
            m_nPassengerCar = 0;
        if (!world.m_CutsceneMgr.m_bPlaying && !world.m_nArea && sa::CTransit::EnterPressed() &&
            world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_PLAYER_CONTROL_ON, 0))
            Use(world);
    }

    CVector CTrain::Platform(CWorld& world, const sa::tPose& pose) const
    {
        // LCS has both island and side platforms. A side inherited from the
        // previous stop can lead to the parallel track at the next station.
        CVector exit = pose.ToWorld({m_fSide * 3.f, 0, 1.4f});
        float best = -1.f;
        for (float side : {m_fSide, -m_fSide})
            for (float offset : {3.f, 3.9f})
            {
                const auto p = pose.ToWorld({side * offset, 0, 2.1f});
                const float z = world.Ground(p, "train");
                const float rise = z - pose.position.z;
                if (rise < -.85f || rise > 1.7f || rise <= best + .05f)
                    continue;
                best = rise;
                exit = {p.x, p.y, z + 1.05f};
            }
        return exit;
    }

    bool CTrain::Use(CWorld& world)
    {
        auto& engine = world.m_ScriptEngine;
        const int ped = world.m_Player.m_nActor;
        if (!world.IsPedValid(ped) || (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped) && !m_nPassengerCar))
            return false;
        const auto at = world.GetPosition(ped);
        for (const auto& line : m_Lines)
            for (unsigned i = 0; i < line.cars.size(); ++i)
            {
                const auto car = line.cars[i];
                if (!car || !sa::CTransit::IsModel(car, m_nModel) ||
                    line.route.Sample(line.clock + (i / 2) * 65536, line.period).door < .75f)
                    continue;
                const auto pose = sa::CTransit::Pose(car);
                if (m_nPassengerCar)
                {
                    if (car != m_nPassengerCar)
                        continue;
                    auto exit = Platform(world, pose);
                    engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_FROM_CAR_TO_COORD, ped, exit.x, exit.y, exit.z);
                    if (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
                        return false;
                    m_nPassengerCar = 0;
                    engine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                    return true;
                }
                const auto p = pose.ToLocal(at);
                if (std::abs(p.x) > 4.5f || std::abs(p.y) > 9.8f || p.z < -.5f || p.z > 3.6f)
                    continue;
                for (int seat = 0; seat < 3; ++seat)
                {
                    if (!engine.ExecuteCommand(sa::COMMAND_IS_CAR_PASSENGER_SEAT_FREE, car, seat))
                        continue;
                    engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR_AS_PASSENGER, ped, car, seat);
                    if (!engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, car))
                        return false;
                    m_nPassengerCar = car;
                    m_fSide = p.x < 0 ? -1.f : 1.f;
                    return true;
                }
            }
        return false;
    }

    void CTrain::Clear(CWorld& world)
    {
        if (!m_nModel)
            return;
        for (auto& line : m_Lines)
            for (auto& handle : line.cars)
                sa::CTransit::Destroy(world, handle, m_nModel);
        for (auto it = m_Lines.rbegin(); it != m_Lines.rend(); ++it)
            it->track.Restore();
        world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, m_nModel);
        m_nModel = m_nPassengerCar = 0;
    }
}
