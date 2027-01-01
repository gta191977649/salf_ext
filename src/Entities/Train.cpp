#include "Entities/Train.h"
#include "Core/GameResources.h"
#include "Core/FileMgr.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/VehicleAudio.h"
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
            const char* name = i ? "train2.dat" : "train.dat";
            auto path = CGameResources::Active().m_Manifest.m_Root / "data" / name;
            if (auto it = host::activeMods.find(name); it != host::activeMods.end())
                path = fs::path(CFileMgr::Lab) / it->second;
            std::ifstream file(path);
            line.cameras.clear();
            line.currentCamera = 0;
            for (std::string row; std::getline(file, row) && !row.starts_with(';');)
            {
                std::ranges::replace(row, ',', ' ');
                std::istringstream fields(row);
                tCameraNode node{};
                for (auto* p : {&node.eye, &node.aim, &node.minimum, &node.maximum})
                    fields >> p->x >> p->y >> p->z;
                if (fields >> node.fov >> node.nearClip && node.fov > 0.f && node.fov < 180.f &&
                    node.nearClip > 0.f && std::isfinite(node.eye.GetLength()) && std::isfinite(node.aim.GetLength()))
                    line.cameras.push_back(node);
            }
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
        bool boardingStopped = false;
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
                if (handle == m_nBoardingCar)
                    boardingStopped = state.stopped;
                CVehicleAudio::Train(handle, !(i & 1), state.speed);
                sa::CTransit::Lights(handle, world.m_apCoronaTextures[1], !(i & 1), i & 1);
            }
        }
        if (m_nPassengerCar && (!sa::CTransit::IsModel(m_nPassengerCar, m_nModel) ||
            !world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, world.m_Player.m_nActor, m_nPassengerCar)))
            m_nPassengerCar = 0;
        auto& engine = world.m_ScriptEngine;
        const auto ped = world.m_Player.m_nActor;
        const bool control = !world.m_CutsceneMgr.m_bPlaying && !world.m_nArea && world.IsPedValid(ped) &&
                             engine.ExecuteCommand(sa::COMMAND_IS_PLAYER_CONTROL_ON, 0);
        UpdateView(world, control && m_nPassengerCar);
        if (m_nBoardingCar)
        {
            m_nBoardingTime += dt;
            const auto car = m_nBoardingCar;
            if (!control || !boardingStopped || !sa::CTransit::IsModel(car, m_nModel) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped) ||
                !engine.ExecuteCommand(sa::COMMAND_IS_CAR_PASSENGER_SEAT_FREE, car, m_nSeat))
            {
                m_nBoardingCar = 0;
                return;
            }
            if (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_PLAYING_ANIM, ped, "TRAIN_getin"))
            {
                m_bPlaying = true;
                engine.ExecuteCommand(sa::COMMAND_GET_CHAR_ANIM_CURRENT_TIME, ped, "TRAIN_getin", sa::tScriptOutput{0});
                if (engine.GetFloatResult(0) < .95f)
                    return;
            }
            else if (!m_bPlaying && m_nBoardingTime < 500)
                return;
            m_nBoardingCar = 0;
            const auto local = sa::CTransit::Pose(car).ToLocal(world.GetPosition(ped));
            if (!m_bPlaying || std::abs(local.x) > 4.5f || std::abs(local.y) > 9.8f ||
                local.z < -.5f || local.z > 3.6f)
                return;
            engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR_AS_PASSENGER, ped, car, m_nSeat);
            if (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, car))
                m_nPassengerCar = car;
            return;
        }
        if (control && sa::CTransit::EnterPressed())
            Use(world);
    }

    void CTrain::CycleView()
    {
        if (m_nPassengerCar)
            m_nView = (m_nView + 1) % 3;
    }

    void CTrain::UpdateView(CWorld& world, bool riding)
    {
        const int previous = m_nView;
        if (!riding)
            m_nView = 0;
        else if (sa::CTransit::CameraPressed())
            CycleView();
        if (!m_nView)
        {
            if (previous && !world.m_CutsceneMgr.m_bPlaying && !world.m_nArea &&
                world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_PLAYER_CONTROL_ON, 0))
                world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
            return;
        }
        for (auto& line : m_Lines)
        {
            const auto it = std::ranges::find(line.cars, m_nPassengerCar);
            if (it == line.cars.end())
                continue;
            const auto lead = line.cars[(it - line.cars.begin()) & ~1];
            const auto pose = sa::CTransit::Pose(sa::CTransit::IsModel(lead, m_nModel) ? lead : m_nPassengerCar);
            // LCS Process_Train_Camera_Control keeps the current node while
            // its volume contains the train. A 999 triplet tracks the train.
            if (m_nView == 2)
                for (size_t i = 0; i < line.cameras.size(); ++i)
                {
                    const auto index = (line.currentCamera + i) % line.cameras.size();
                    const auto& node = line.cameras[index];
                    const auto p = pose.position;
                    if (p.x < node.minimum.x || p.x > node.maximum.x || p.y < node.minimum.y ||
                        p.y > node.maximum.y || p.z < node.minimum.z || p.z > node.maximum.z)
                        continue;
                    line.currentCamera = index;
                    const bool follow = node.aim.x == 999.f && node.aim.y == 999.f && node.aim.z == 999.f;
                    world.m_Camera.Aim(world.m_ScriptEngine, {node.eye, follow ? p : node.aim});
                    world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_NEAR_CLIP, node.nearClip);
                    world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_CAMERA_SET_LERP_FOV, node.fov, node.fov, 100, 0);
                    return;
                }
            // Stay on the track if a replacement timetable has no authored shot.
            world.m_Camera.Aim(world.m_ScriptEngine, {pose.ToWorld({0, 10.5f, 2.f}), pose.ToWorld({0, 35.f, 1.f})});
            return;
        }
    }

    void CTrain::PlayDoorAnimation(CWorld& world, const char* clip, CVector direction)
    {
        const auto ped = world.m_Player.m_nActor;
        const auto block = CAnimManager::LibertyBlockName(54);
        world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, ped, direction.Heading());
        world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_PLAY_ANIM_NON_INTERRUPTABLE, ped, clip,
                                            block.c_str(), 8.f, 0, 0, 0, 0, -1);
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
        if (Boarding() || !world.IsPedValid(ped) ||
            (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped) && !m_nPassengerCar) ||
            engine.ExecuteCommand(sa::COMMAND_IS_CHAR_PLAYING_ANIM, ped, "TRAIN_getout"))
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
                    m_nView = 0;
                    engine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                    PlayDoorAnimation(world, "TRAIN_getout", pose.Right() * pose.ToLocal(exit).x);
                    engine.ExecuteCommand(sa::COMMAND_SET_CAMERA_BEHIND_PLAYER);
                    return true;
                }
                const auto p = pose.ToLocal(at);
                if (std::abs(p.x) > 4.5f || std::abs(p.y) > 9.8f || p.z < -.5f || p.z > 3.6f)
                    continue;
                for (int seat = 0; seat < 3; ++seat)
                {
                    if (!engine.ExecuteCommand(sa::COMMAND_IS_CAR_PASSENGER_SEAT_FREE, car, seat))
                        continue;
                    if (!world.m_CutsceneMgr.m_Animations.RequestLibertyBlock(ResourcePath("ANIM"), 54, 0))
                        return false;
                    m_nBoardingCar = car;
                    m_nSeat = seat;
                    m_nBoardingTime = 0;
                    m_bPlaying = false;
                    m_fSide = p.x < 0 ? -1.f : 1.f;
                    PlayDoorAnimation(world, "TRAIN_getin", pose.Right() * -m_fSide);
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
        UpdateView(world, false);
        m_nModel = m_nPassengerCar = m_nBoardingCar = 0;
    }
}
