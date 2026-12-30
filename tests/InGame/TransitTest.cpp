#include "Core/Game.h"
#include "Renderer/Coronas.h"

namespace stories
{
    void CGame::TransitTest(unsigned ms)
    {
        char mode[16]{};
        const auto size = GetEnvironmentVariableA("STORIES_TRANSIT_TEST", mode, sizeof mode);
        if (!size || size >= sizeof mode)
            return;
        const std::string_view test(mode);
        const bool service = test == "service";
        const bool foot = test == "walk" || (service && !m_bTransitWalked);
        const bool crossing = test == "crossing" || (service && !foot);
        const bool scheduled = test == "rail" || service;
        const bool enabled = foot || crossing || test == "both" || test == "rail" || test == "ferry";
        if (!enabled || ms < m_nTransitDue || m_nTransitStep == 100)
            return;
        auto& w = *m_pWorld;
        auto& engine = w.m_ScriptEngine;
        const int ped = w.m_Player.m_nActor;
        auto& trains = w.m_Trains;
        if (w.m_nArea || w.m_CutsceneMgr.m_bPlaying || !trains.m_Lines[0].cars[0])
            return;
        m_nTransitDue = ms + 1500;
        if (!m_nTransitStep && (foot || test == "ferry" || test == "crossing"))
            m_nTransitStep = 10;
        const auto step = m_nTransitStep++;
        if (step != 14 && step != 20 && step != 17 && step % 5 != 3)
            m_Output << "TRANSIT test step=" << step << " ms=" << ms << std::endl;
        auto lamps = [&](int handle)
        {
            // Sample SA's actual registered lights after the camera settles.
            const auto key = reinterpret_cast<u32>(sa::CTransit::Vehicle(handle)) + 0x100;
            unsigned mask = 0;
            for (const auto& light : CCoronas::Registered())
            {
                const unsigned slot = light.id - key;
                if (slot < 4 && light.texture && light.faded)
                    mask |= 1u << slot;
            }
            m_Output << "TRANSIT lights=" << handle << " front=" << (mask & 3) << " rear=" << (mask >> 2)
                     << std::endl;
        };
        if (step < 10)
        {
            auto& line = trains.m_Lines[step / 5];
            const auto car = line.cars[0];
            if (scheduled && step % 5 == 3 && line.clock < line.route.StopTime(1, line.period))
            {
                Require(ms < m_nTransitLimit && engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, car),
                        "Train lost passenger before scheduled stop");
                m_nTransitStep = step;
                m_nTransitDue = ms + 120;
                return;
            }
            const auto pose = sa::CTransit::Pose(car);
            const auto pos = w.GetPosition(ped);
            const auto p = pose.position;
            m_Output << "TRANSIT train=" << car << " at=" << p.x << "," << p.y << "," << p.z
                     << " ped=" << pos.x << "," << pos.y << "," << pos.z << " passenger="
                     << engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, car) << std::endl;
            switch (step % 5)
            {
            case 0:
                m_Output << "ASSIST sample rail stop and move observer to platform" << std::endl;
                line.clock = line.route.StopTime(0, line.period);
                break;
            case 1:
            {
                auto side = trains.Platform(w, pose);
                w.SelectArea(0, side);
                w.PlacePed(ped, side, true);
                w.m_Camera.Aim(engine, {pose.ToWorld({6, 20, 4}), pose.position});
                break;
            }
            case 2:
                lamps(car);
                lamps(line.cars[1]);
                m_nTransitLimit = ms + line.period;
                Require(trains.Use(w), "Could not board train");
                m_Output << "TRANSIT enter=1" << std::endl;
                engine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                break;
            case 3:
                Require(trains.m_nPassengerCar == car && engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, car),
                        "Lost train passenger");
                if (!scheduled)
                    line.clock = line.route.StopTime(1, line.period);
                break;
            case 4:
                Require(trains.m_nPassengerCar == car && (pos - p).GetLength() < 10.f && trains.Use(w) &&
                            !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped), "Train arrival failed");
                m_Output << "TRANSIT leave=1" << std::endl;
                if (step == 9 && scheduled)
                {
                    m_Output << "TRANSIT PASS scheduled rail travel" << std::endl;
                    m_nTransitStep = 100;
                }
                break;
            }
            return;
        }
        auto& ferry = w.m_Ferry;
        auto& boat = ferry.m_Boats[0];
        if (step == 10)
        {
            m_Output << "ASSIST ferry route, test clock, vehicle and player placement" << std::endl;
            ferry.EnableFerryPath(0, w);
            ferry.m_bDisabled = true;
            ferry.m_bDeck = true;
            ferry.m_nClock = ferry.m_Route.StopTime(0, CFerry::Period);
            return;
        }
        if (!sa::CTransit::IsModel(boat.handle, w.m_ModelInfo.GetModelId(192)))
            throw std::runtime_error("Lost native ferry");
        const auto& pose = boat.pose;
        const auto pos = pose.position;
        auto p = w.GetPosition(ped);
        const int car = m_nTransitVehicle;
        const auto local = pose.ToLocal(p);
        if (step == 12)
            lamps(boat.handle);
        if (foot && (step == 12 || step == 19))
        {
            engine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, ped);
            const auto target = pose.ToWorld({2.58f, step == 12 ? -8.4f : -33.f, 3.8f});
            engine.ExecuteCommand(sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD, ped, target.x, target.y, target.z, 6, -1);
            m_nTransitLimit = ms + 40000;
            m_nTransitStep = step == 12 ? 14 : 20;
            m_nTransitDue = ms + 250;
            return;
        }
        if (step == 14 || step == 20)
        {
            const bool driving = foot ? !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped)
                                      : engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, car);
            if (foot)
                m_Output << "TRANSIT walk=" << local.x << "," << local.y << "," << local.z << std::endl;
            Require(driving && local.z > 2 && local.z < 6 && std::abs(local.x) < 5,
                    "Lost ferry test driver or deck contact");
            if (local.y > (step == 14 ? -8.f : -30.f))
            {
                Require(ms < m_nTransitLimit, "Ferry road test obstructed");
                if (!foot)
                    engine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, car, 7.f);
                m_nTransitStep = step;
                m_nTransitDue = ms + 100;
                return;
            }
        }
        m_Output << "TRANSIT ferry=" << boat.handle << " at=" << pos.x << "," << pos.y << "," << pos.z
                 << " docked=" << boat.docked << " door=" << boat.door
                 << " player=" << local.x << "," << local.y << "," << local.z
                 << " driver=" << (car && engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, car))
                 << " carrier=" << sa::CTransit::Attached(car) << std::endl;
        switch (step)
        {
        case 11:
        {
            const auto side = pose.ToWorld({2.58f, 29, 4.f});
            w.SelectArea(0, side);
            w.PlacePed(ped, side, true);
            ferry.SetDoor(0, true, side);
            w.m_Camera.Aim(engine, {pose.ToWorld({26, 35, 16}), pos});
            break;
        }
        case 12:
        {
            const auto slot = w.m_ModelInfo.GetModelId(152);
            const auto point = pose.ToWorld({2.58f, 29.f, 4.1f});
            engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, slot);
            engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
            engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, slot, point.x, point.y, point.z, sa::tScriptOutput{0});
            m_nTransitVehicle = engine.GetResult();
            Require(sa::CTransit::IsModel(m_nTransitVehicle, slot), "Transit test car unavailable");
            engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, m_nTransitVehicle, pose.forward.Heading() + 180);
            engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, ped, m_nTransitVehicle);
            engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, slot);
            w.m_Camera.Aim(engine, {pose.ToWorld({4, 39, 8}), pose.ToWorld({1, 15, 4})});
            break;
        }
        case 13:
            m_nTransitLimit = ms + 13000;
            engine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, car, 7.f);
            m_nTransitDue = ms + 100;
            break;
        case 14:
            if (foot)
            {
                engine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS_IMMEDIATELY, ped);
                engine.ExecuteCommand(sa::COMMAND_TASK_STAND_STILL, ped, -1);
            }
            else
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, car, 0.f);
            ferry.SetDoor(0, false, p);
            break;
        case 15:
            // Record where the driver actually parked, including any steering
            // on the ramp. Compare future deck coordinates with this point.
            m_TransitParking = local;
            ferry.m_nClock = ferry.m_Route.StopTime(0, CFerry::Period) + 245;
            ferry.m_bDisabled = false;
            engine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
            m_nTransitDue = ms + 4000;
            break;
        case 16:
            Require(foot ? (local - m_TransitParking).GetLength() < .35f : sa::CTransit::Attached(car) == boat.handle,
                    "Ferry lost passenger or car");
            w.m_Camera.Aim(engine, {pose.ToWorld({32, 10, 14}), pos});
            m_nTransitDue = ms + 4000;
            break;
        case 17:
            if (crossing && !boat.docked)
            {
                Require(sa::CTransit::Attached(car) == boat.handle && (local - m_TransitParking).GetLength() < .35f &&
                            engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, car), "Lost driver in transit");
                w.m_Camera.Aim(engine, {pose.ToWorld({29, 17, 12}), pos});
                m_nTransitStep = step;
                m_nTransitDue = ms + 75;
                return;
            }
            if (!crossing)
                ferry.Skip(0);
            ferry.m_bDisabled = true;
            engine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
            break;
        case 18:
            Require(boat.docked && !sa::CTransit::Attached(car) && (local - m_TransitParking).GetLength() < .55f, "Ferry cargo misplaced after arrival");
            ferry.SetDoor(0, true, pose.ToWorld({0, -25, 3}));
            w.m_Camera.Aim(engine, {pose.ToWorld({7, -38, 8}), pose.ToWorld({1, -15, 4})});
            break;
        case 19:
            m_nTransitLimit = ms + 9000;
            engine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, car, 7.f);
            m_nTransitDue = ms + 100;
            break;
        case 20:
            if (foot)
                engine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, ped);
            else
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, car, 0.f);
            engine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
            m_Output << (foot ? "TRANSIT PASS pedestrian ashore" : "TRANSIT PASS ferry driver and vehicle ashore")
                     << std::endl;
            if (foot && service)
            {
                m_bTransitWalked = true;
                m_nTransitStep = 10;
                ferry.DisableFerryPath(0, w);
            }
            else if (service)
            {
                // Run the train last. Its first subway stop can trigger
                // police pursuit in a save with locked islands.
                auto pier = pose.ToWorld({0, -32, 4});
                engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_FROM_CAR_TO_COORD, ped, pier.x, pier.y, pier.z);
                engine.ExecuteCommand(sa::COMMAND_DELETE_CAR, car);
                m_nTransitVehicle = 0;
                m_nTransitStep = 0;
                ferry.DisableFerryPath(0, w);
            }
            else
                m_nTransitStep = 100;
            break;
        }
    }
}
