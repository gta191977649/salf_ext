#include "Core/GameResources.h"
#include "Animation/AnimBlendAssociation.h"
#include "Core/Game.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"

namespace stories
{
    void CGame::JetSkiTest(unsigned ms)
    {
        auto& world = *m_pWorld;
        auto& engine = world.m_ScriptEngine;
        auto& models = world.m_ModelInfo;
        const int actor = world.m_Player.m_nActor;
        const std::array ids{models.GetModelId(233), models.GetModelId(247), 473, 606};
        if (!m_bWorldStarted)
        {
            m_bWorldStarted = true;
            Require(std::set<int>(ids.begin(), ids.end()).size() == ids.size(), "Vehicle slots overlap");
            engine.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, 12, 0);
            engine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES_NO_OFFSET, actor, 1801.2f, 0.f, .2f);
            engine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, 1800.f, 0.f, 0.f);
            for (int model : ids)
                engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, model);
            engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
            const std::array<float, 4> offset{0.f, -6.f, 6.f, -11.f};
            for (size_t i = 0; i < ids.size(); ++i)
            {
                const int model = ids[i];
                const bool loaded = engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model);
                m_Output << "FLEET request=" << model << " loaded=" << loaded << "\n" << std::flush;
                Require(loaded, "Fleet model load");
                engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, model, 1800.f + offset[i], 0.f, .25f,
                                      sa::tScriptOutput{0});
                const int car = m_TestFleet[i] = engine.GetResult();
                Require(car > 0 && engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, car), "Fleet creation");
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, car, 0.f);
                engine.ExecuteCommand(sa::COMMAND_LOCK_CAR_DOORS, car, 1);
                if (i == 3)
                    engine.ExecuteCommand(sa::COMMAND_FREEZE_CAR_POSITION, car, 1);
                if (i < 2)
                    models.ApplyHandling(car, i == 0 ? 233 : 247);
                const auto vehicle = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(car);
                const int actual = *reinterpret_cast<uint16_t*>(vehicle + sa::addr::EntityModelOffset);
                m_Output << "FLEET model=" << actual << " car=" << car
                         << " type=" << *reinterpret_cast<int*>(vehicle + sa::addr::VehicleType)
                         << " mass=" << *reinterpret_cast<float*>(vehicle + sa::addr::PhysicalMass) << "\n" << std::flush;
                Require(actual == model && CBoat::IsBoat(vehicle) == (i < 3), "Fleet type mismatch");
            }
            world.m_Camera.Aim(engine, {{1803.f, -10.f, 4.f}, {1800.f, 0.f, 0.f}});
            const auto& cfg = CGameResources::Active().m_Handling.at(233);
            using namespace sa::addr;
            const auto vehicle = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(m_TestFleet[0]);
            const auto base = *reinterpret_cast<u8**>(vehicle + VehicleHandling);
            const auto hull = *reinterpret_cast<u8**>(vehicle + BoatHandling);
            const auto paint = *reinterpret_cast<u32**>(CarColoursOperand);
            const auto& expected = models.m_CarColours.at({ids[0], 0});
            const bool colours = (paint[vehicle[VehiclePaint]] & 0xffffff) == expected[0] &&
                                 (paint[vehicle[VehiclePaint + 1]] & 0xffffff) == expected[1];
            const bool match = cfg.boat && hull && base &&
                !memcmp(base + HandlingSuspension, cfg.boat->suspension.data(), sizeof(cfg.boat->suspension)) &&
                !memcmp(hull + 4, cfg.boat->dynamics.data(), sizeof(cfg.boat->dynamics)) &&
                *reinterpret_cast<float*>(vehicle + PhysicalMass) == cfg.mass &&
                *reinterpret_cast<float*>(vehicle + PhysicalTurnMass) == cfg.turn * .5f &&
                *reinterpret_cast<float*>(vehicle + PhysicalBuoyancy) == cfg.boat->buoyancy &&
                *reinterpret_cast<float*>(base + HandlingAcceleration) == cfg.acceleration &&
                *reinterpret_cast<float*>(base + HandlingMaxSpeed) == cfg.maxSpeed;
            m_Output << "RIDE cfg=" << match << " paint=" << colours << " slots=" << int(vehicle[VehiclePaint])
                     << "," << int(vehicle[VehiclePaint + 1]) << " thrust=" << cfg.boat->dynamics[0]
                     << " acceleration=" << cfg.acceleration << " max=" << cfg.maxSpeed << "\n" << std::flush;
            m_nDoorDue = ms;
        }
        const auto elapsed = ms - m_nDoorDue;
        const int jet = m_TestFleet[0];
        models.UpdateVehicles();
        if (elapsed >= 2000 && m_Captures.insert(660000).second)
        {
            VcsSnapshot(660000);
            engine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
            engine.ExecuteCommand(sa::COMMAND_SET_CAMERA_BEHIND_PLAYER);
        }
        if (elapsed >= 3800 && m_Captures.insert(660001).second)
        {
            const auto p = world.GetPosition(actor);
            m_RideStart = world.GetPosition(jet, true);
            m_Output << "RIDE player=" << p.x << "," << p.y << "," << p.z << " jet=" << m_RideStart.x << ","
                     << m_RideStart.y << "," << m_RideStart.z
                     << " swimming=" << engine.ExecuteCommand(sa::COMMAND_IS_CHAR_SWIMMING, actor)
                     << " wet=" << engine.ExecuteCommand(sa::COMMAND_IS_CAR_IN_WATER, jet) << "\n" << std::flush;
            VcsSnapshot(660001);
        }
        CBoat::TryBoard(world);
        if (elapsed >= 4800 && m_Captures.insert(660010).second)
            world.m_Camera.Aim(engine, {{1803.f, .5f, 1.1f}, {1800.f, 0.f, .55f}});
        if (elapsed >= 5300 && m_Captures.insert(660011).second)
            VcsSnapshot(660011);
        if (elapsed >= 5820 && m_Captures.insert(660013).second)
            VcsSnapshot(660013);
        if (elapsed >= 6670 && m_Captures.insert(660002).second)
        {
            VcsSnapshot(660002);
            engine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
        }
        if (elapsed >= 6900 && elapsed < 31500)
        {
            using namespace sa::addr;
            const auto car = reinterpret_cast<const u8*(__cdecl*)(int)>(GetVehicle)(jet);
            Require(car, "JetSki camera target disappeared");
            const auto matrix = *reinterpret_cast<const u8* const*>(car + PlaceableMatrix);
            auto right = *reinterpret_cast<const CVector*>(matrix);
            auto forward = *reinterpret_cast<const CVector*>(matrix + 0x10);
            right.z = forward.z = 0.f;
            const auto at = *reinterpret_cast<const CVector*>(matrix + MatrixPosition);
            const bool close = elapsed >= 24000;
            const auto eye = at + right * (close ? -3.5f : 3.4f) - forward * (close ? 1.f : 5.f);
            world.m_Camera.Aim(engine, {eye + CVector{0.f, 0.f, close ? 1.4f : 2.15f},
                                        at + CVector{0.f, 0.f, .45f}});
        }
        if (elapsed >= 31500 && m_Captures.insert(660012).second)
        {
            engine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
            m_Output << "RIDE end\n" << std::flush;
        }
        if (elapsed >= 8450 && m_Captures.insert(660003).second)
            VcsSnapshot(660003);
        if (elapsed >= 18500 && m_Captures.insert(660004).second)
        {
            bool valid = true;
            for (size_t i = 0; i < ids.size(); ++i)
            {
                const int handle = m_TestFleet[i];
                if (!engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, handle))
                {
                    valid = false;
                    continue;
                }
                engine.ExecuteCommand(sa::COMMAND_GET_CAR_MODEL, handle, sa::tScriptOutput{0});
                valid &= engine.GetResult() == ids[i] &&
                         (models.m_Elements.Find({eElement::Vehicle, handle}) != nullptr) == (i < 2);
            }
            const auto car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(jet);
            const bool driver = car && *reinterpret_cast<void**>(car + sa::addr::VehicleDriver) ==
                                       *reinterpret_cast<void**>(sa::addr::PlayerPed);
            const float distance = car ? (world.GetPosition(jet, true) - m_RideStart).GetLength() : 0.f;
            m_Output << "RIDE fleet=" << valid << " driver=" << driver << " distance=" << distance
                     << " pass=" << (valid && driver && distance > 2.f) << "\n" << std::flush;
            VcsSnapshot(660004);
        }
        for (unsigned when : {4300u, 5800u, 7500u, 8500u, 9200u, 10400u, 11000u, 12700u, 14000u, 15500u, 17000u, 18500u, 20000u, 21500u, 23000u, 25000u, 26100u, 28300u, 30100u, 31200u})
        {
            if (elapsed < when || !m_Captures.insert(670000 + when).second)
                continue;
            using namespace sa::addr;
            const auto car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(jet);
            Require(car, "JetSki disappeared");
            const auto p = world.GetPosition(actor);
            auto ped = *reinterpret_cast<u8**>(PlayerPed);
            const auto clump = *reinterpret_cast<void**>(ped + EntityClump);
            for (const auto name : {"js_on_r", "js_off_r", "js_on_l", "v187", "v190"})
            {
                const auto assoc = reinterpret_cast<tAssociationState*(__cdecl*)(void*, const char*)>(GetAssociation)(
                    clump, name);
                if (assoc && assoc->amount > .5f)
                    m_Output << "RIDE motion=" << name << " t=" << when << " elapsed=" << assoc->time
                             << " weight=" << assoc->amount << "\n";
            }
            engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEADING, jet, sa::tScriptOutput{0});
            const auto matrix = *reinterpret_cast<u8**>(car + PlaceableMatrix);
            const auto at = *reinterpret_cast<const CVector*>(matrix + MatrixPosition);
            float water{};
            using Level = bool(__cdecl*)(float, float, float, float&, u8, CVector*);
            const bool surface = reinterpret_cast<Level>(GetWaterLevel)(at.x, at.y, at.z, water, 1, nullptr);
            const auto speed = reinterpret_cast<CVector*>(car + MoveSpeedOffset)->GetLength();
            m_Output << "RIDE t=" << when << " heading=" << engine.GetFloatResult(0)
                     << " z=" << at.z << " water=" << (surface ? water : -999.f)
                     << " freeboard=" << at.z - water << " pitch=" << reinterpret_cast<CVector*>(matrix + 0x10)->z
                     << " up=" << reinterpret_cast<CVector*>(matrix + 0x20)->z
                     << " speed=" << speed
                     << " lean=" << *reinterpret_cast<float*>(car + PhysicalCentre)
                     << " driver=" << (*reinterpret_cast<void**>(car + VehicleDriver) != nullptr)
                     << " swimming=" << engine.ExecuteCommand(sa::COMMAND_IS_CHAR_SWIMMING, actor)
                     << " range=" << (p - world.GetPosition(jet, true)).GetLength() << "\n" << std::flush;
            if (when == 14000 || when == 15500 || when >= 26100)
                VcsSnapshot(670000 + when);
        }
    }
} // namespace stories
