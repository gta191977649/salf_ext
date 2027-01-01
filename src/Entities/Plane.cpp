#include "Entities/Plane.h"
#include "Core/GameResources.h"
#include "Installer/PackageLocator.h"
#include "Installer/TrafficConverter.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Transit.h"
#include "World/World.h"

namespace stories
{
    void CPlane::Load(CWorld& world)
    {
        const auto& manifest = CGameResources::Active().m_Manifest;
        std::ifstream file(manifest.m_Root / install::FlightPath);
        std::istringstream temporary;
        if (!file)
        {
            // A read-only multi-instance session can precede the first upgrade.
            const auto path = install::CPackageLocator::Disc(manifest.m_Root, manifest.m_Story);
            if (path.empty())
            {
                world.m_Scripts.m_Log << "AIR missing flight data and source disc\n";
                return;
            }
            install::CISOReader disc(path, manifest.m_Story);
            const auto data = install::ConvertFlight(disc, world.IsLcs());
            temporary.str(std::string(data.begin(), data.end()));
        }
        std::istream& in = file ? static_cast<std::istream&>(file) : temporary;
        Require(bool(in >> m_nSource >> m_nPoliceHeli >> m_fTakeoff >> m_fLanding), "Missing aircraft profile");
        m_Route.Load(in, 0);
        Require(m_fTakeoff > 0 && m_fLanding > m_fTakeoff && m_fLanding < m_Route.m_fLength,
                "Invalid runway distances");
        world.m_Scripts.m_Log << "AIR route nodes=" << m_Route.m_Nodes.size() << " plane=" << m_nSource
                              << " police=" << m_nPoliceHeli << " cached=" << file.is_open() << std::endl;
    }

    void CPlane::Process(CWorld& world)
    {
        if (!m_nSource)
            return;
        // SLUS-21590 0x3D9320 disables both route updates (0x22D1F8)
        // and display (0x22D494). Rejoin the clock when re-enabled.
        if (!world.m_Zones.m_bAllowPlanes)
        {
            Clear(world);
            return;
        }
        auto& engine = world.m_ScriptEngine;
        if (!m_nModel)
        {
            const int model = world.m_ModelInfo.GetModelId(m_nSource);
            Require(model > 0 && reinterpret_cast<bool(__cdecl*)(int)>(sa::addr::IsPlaneModel)(model),
                    "Invalid Stories passenger plane");
            engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, model);
            engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
            Require(engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model), "Passenger plane unavailable");
            m_nModel = model;
        }
        // SLUS-21423 0x261D10 and SLUS-21590 0x22D1F8 stagger three planes on the game clock.
        constexpr unsigned period = 0x80000;
        const unsigned clock = *reinterpret_cast<const unsigned*>(sa::addr::TimeInMilliseconds);
        for (unsigned i = 0; i < m_Handles.size(); ++i)
        {
            const auto sample = m_Route.Sample(clock + i * (period / 3), period);
            const auto d = sample.distance;
            const auto rear = m_Route.Point(d - 30), front = m_Route.Point(d + 30);
            auto position = (rear + front) * .5f;
            position.z += 4.3f;
            // SLUS-21423 0x2628C8 and SLUS-21590 0x22DEF8. Pitch up near
            // rotation and touchdown. The third point supplies bank in turns.
            const auto pitch = [](float delta, float before, float after)
            {
                return std::max(0.f, 1.f - std::abs(delta) / (delta < 0 ? before : after));
            };
            const float lift = pitch(d - m_fTakeoff, 70, 100) + pitch(d - m_fLanding, 200, 70);
            const auto unit = [](CVector v) { return v * (1.f / v.GetLength()); };
            auto forward = unit(front - rear);
            forward.z += .4f * lift;
            forward = unit(forward);
            CVector right{forward.y, -forward.x, 0};
            if (d >= m_fTakeoff && d < m_fLanding)
            {
                const auto ahead = unit(m_Route.Point(d + 90) - rear);
                right.z = 3.f * (forward.x * ahead.y - forward.y * ahead.x);
            }
            auto& handle = m_Handles[i];
            if (!sa::CTransit::IsModel(handle, m_nModel))
            {
                engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, m_nModel, position.x, position.y, position.z,
                                      sa::tScriptOutput{0});
                handle = engine.GetResult();
                Require(sa::CTransit::IsModel(handle, m_nModel), "Could not create passenger plane");
                world.m_ModelInfo.m_Elements.Bind({eElement::Vehicle, handle}, m_nSource, m_nModel);
                world.m_ModelInfo.ApplyHandling(handle, m_nSource);
                engine.ExecuteCommand(sa::COMMAND_LOCK_CAR_DOORS, handle, 2);
                engine.ExecuteCommand(sa::COMMAND_FREEZE_CAR_POSITION, handle, 1);
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_COLLISION, handle, 0);
                world.m_Scripts.m_Log << "AIR create model=" << m_nModel << " handle=" << handle
                                      << " slot=" << i << " distance=" << d << std::endl;
            }
            sa::CTransit::Fly(handle, {position, forward}, unit(right), sample.speed);
        }
    }

    void CPlane::Clear(CWorld& world)
    {
        if (!m_nModel)
            return;
        for (auto& handle : m_Handles)
            sa::CTransit::Destroy(world, handle, m_nModel);
        world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, m_nModel);
        m_nModel = 0;
    }
}
