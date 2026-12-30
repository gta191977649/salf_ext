#include "Entities/Boat.h"
#include "Core/Vector.h"
#include "Platform/SA/Addresses.h"

namespace stories
{
    CBoat::CBoat(eChassis chassis, const tBoatProfile& profile) : m_Profile(profile), m_Chassis(chassis)
    {
        Require(Supports(chassis), "Expected a boat chassis");
        m_Handling.dynamics = profile.dynamics;
    }

    bool CBoat::Supports(eChassis chassis)
    {
        return chassis == eChassis::Boat || chassis == eChassis::JetSki;
    }

    bool CBoat::IsBoat(const u8* vehicle)
    {
        return vehicle && *reinterpret_cast<const int*>(vehicle + sa::addr::VehicleType) == 5;
    }

    bool CBoat::IsInWater(const u8* vehicle)
    {
        return IsBoat(vehicle) && (vehicle[sa::addr::BoatFlags] & 1);
    }

    bool CBoat::CanBind(const u8* vehicle)
    {
        return IsBoat(vehicle) && *reinterpret_cast<void* const*>(vehicle + sa::addr::BoatHandling);
    }

    void CBoat::WriteHandling(u8* handling, const tBoatProfile& profile)
    {
        using namespace sa::addr;
        memcpy(handling + HandlingCentre, profile.centre.data(), sizeof(profile.centre));
        memcpy(handling + HandlingSuspension, profile.suspension.data(), sizeof(profile.suspension));
        handling[HandlingSubmerged] = u8(profile.submerged);
        memcpy(handling + HandlingBuoyancy, &profile.buoyancy, sizeof(float));
    }

    float CBoat::TurnMass(float turn)
    {
        return turn * .5f; // SA CBoat constructor
    }

    void CBoat::Bind(u8* vehicle)
    {
        using namespace sa::addr;
        Require(!m_pOriginal && CanBind(vehicle), "Invalid boat handling binding");
        auto& table = *reinterpret_cast<void**>(vehicle + BoatHandling);
        m_pOriginal = table;
        memcpy(&m_Handling.id, table, sizeof(m_Handling.id));
        m_fOriginalBuoyancy = *reinterpret_cast<float*>(vehicle + PhysicalBuoyancy);
        memcpy(m_OriginalCentre.data(), vehicle + PhysicalCentre, sizeof(m_OriginalCentre));
        table = &m_Handling;
        *reinterpret_cast<float*>(vehicle + PhysicalBuoyancy) = m_Profile.buoyancy;
        m_AppliedCentre = m_Profile.centre;
        memcpy(vehicle + PhysicalCentre, m_AppliedCentre.data(), sizeof(m_AppliedCentre));
    }

    void CBoat::Restore(u8* vehicle)
    {
        using namespace sa::addr;
        if (!m_pOriginal || !IsBoat(vehicle))
            return;
        auto& table = *reinterpret_cast<void**>(vehicle + BoatHandling);
        if (table != &m_Handling)
            return;
        table = std::exchange(m_pOriginal, nullptr);
        auto& buoyancy = *reinterpret_cast<float*>(vehicle + PhysicalBuoyancy);
        if (buoyancy == m_Profile.buoyancy)
            buoyancy = m_fOriginalBuoyancy;
        auto centre = vehicle + PhysicalCentre;
        if (!memcmp(centre, m_AppliedCentre.data(), sizeof(m_AppliedCentre)))
            memcpy(centre, m_OriginalCentre.data(), sizeof(m_OriginalCentre));
        m_fPitch = m_fSteer = 0.f;
    }

    void CBoat::ProcessControl(u8* vehicle)
    {
        using namespace sa::addr;
        if (m_Chassis != eChassis::JetSki || !m_Profile.lean || !IsBoat(vehicle) ||
            *reinterpret_cast<void**>(vehicle + BoatHandling) != &m_Handling)
            return;
        const auto driver = *reinterpret_cast<void**>(vehicle + VehicleDriver);
        const bool player = driver && driver == *reinterpret_cast<void**>(PlayerPed);
        const auto step = *reinterpret_cast<const float*>(TimeStep);
        ProcessPlaning(vehicle, step);
        if (!player && m_fPitch == 0.f && m_fSteer == 0.f)
            return;
        using Axis = int16_t(__thiscall*)(void*);
        auto pad = reinterpret_cast<void*>(PadState);
        const int steer = player ? reinterpret_cast<Axis>(SteeringLeftRight)(pad) : 0;
        const int pitch = player ? reinterpret_cast<Axis>(SteeringUpDown)(pad) : 0;
        m_AppliedCentre = UpdateCentreOfMass(player, steer, pitch, *reinterpret_cast<const float*>(TimeStep));
        memcpy(vehicle + PhysicalCentre, m_AppliedCentre.data(), sizeof(m_AppliedCentre));
        if (player)
            ProcessWaterEffects(vehicle, step);
        else
            m_fSprayDistance = 0.f;
    }

    void CBoat::ProcessPlaning(u8* vehicle, float timeStep)
    {
        using namespace sa::addr;
        const auto matrix = *reinterpret_cast<const u8* const*>(vehicle + PlaceableMatrix);
        if (!matrix || !IsInWater(vehicle) || !(timeStep > 0.f))
            return;
        const auto forward = *reinterpret_cast<const CVector*>(matrix + 0x10);
        const auto up = *reinterpret_cast<const CVector*>(matrix + 0x20);
        const auto velocity = *reinterpret_cast<const CVector*>(vehicle + MoveSpeedOffset);
        const float speed = forward.x * velocity.x + forward.y * velocity.y;
        if (up.z < .65f)
            return;
        using Level = bool(__cdecl*)(float, float, float, float&, u8, CVector*);
        const auto pos = *reinterpret_cast<const CVector*>(matrix + MatrixPosition);
        const float mass = *reinterpret_cast<const float*>(vehicle + PhysicalMass);
        float water;
        if (!reinterpret_cast<Level>(GetWaterLevel)(pos.x, pos.y, pos.z, water, 1, nullptr))
            return;
        // SA squares the immersion of each buoyancy sample. The shallow
        // JetSki keel needs extra displacement before the deck floods.
        const float draft = water - pos.z + .20f;
        if (draft > 0.f && draft < 1.25f)
        {
            const float support = std::clamp(draft * 2.f - velocity.z * 3.f, 0.f, .72f);
            const CVector force{0.f, 0.f, mass * .008f * timeStep * support};
            reinterpret_cast<void(__thiscall*)(u8*, CVector)>(ApplyMoveForce)(vehicle, force);
        }
        if (speed <= .05f)
            return;
        // The short hull has no SA model-specific buoyancy distribution.
        // Sample the planing surface at the forward keel. Keep the native
        // flotation at rest, and leave the hull free to separate from waves.
        const auto arm = forward * 1.05f;
        const auto bow = *reinterpret_cast<const CVector*>(matrix + MatrixPosition) + arm;
        if (!reinterpret_cast<Level>(GetWaterLevel)(bow.x, bow.y, bow.z, water, 1, nullptr))
            return;
        const float depth = water - bow.z + .02f;
        const auto& dynamics = m_Profile.dynamics;
        if (depth <= 0.f || depth > 1.25f || dynamics[3] <= 0.f || dynamics[4] <= 0.f)
            return;
        const float lift = std::min(speed * speed * dynamics[3], dynamics[4]) * std::min(depth * 6.f, 1.f);
        const CVector force{0.f, 0.f, mass * .008f * lift * timeStep};
        reinterpret_cast<void(__thiscall*)(u8*, CVector)>(ApplyMoveForce)(vehicle, force);
        reinterpret_cast<void(__thiscall*)(u8*, CVector, CVector)>(ApplyTurnForce)(vehicle, force, arm);
    }

    static auto WaterEmitter(float surface, float intensity)
    {
        using namespace sa::addr;
        struct tMultiplier { float r, g, b, a, size, rotation, life; };
        using Emit = void(__thiscall*)(void*, const CVector&, const CVector&, float, const tMultiplier&,
                                      float, float, float, bool);
        return [surface, intensity](int slot, CVector at, CVector motion, float size, float life)
        {
            auto system = reinterpret_cast<void**>(FxSystems)[slot];
            if (!system)
                return;
            at.z = surface + .07f;
            const tMultiplier multiplier = slot == 13 ?
                tMultiplier{.54f, .6f, .64f, intensity * .23f, size, 0.f, life} :
                tMultiplier{1.f, 1.f, 1.f, intensity * .36f, size, 0.f, life};
            reinterpret_cast<Emit>(AddParticle)(system, at, motion, 0.f, multiplier, -1.f, 1.f, 1.f, false);
        };
    }

    bool CBoat::FerryWake(u8* vehicle, bool reverse, float speed)
    {
        using namespace sa::addr;
        if (!IsBoat(vehicle) || speed <= .05f)
            return false;
        const auto matrix = *reinterpret_cast<const u8* const*>(vehicle + PlaceableMatrix);
        const auto pos = *reinterpret_cast<const CVector*>(matrix + MatrixPosition);
        const auto forward = *reinterpret_cast<const CVector*>(matrix + 16) * (reverse ? -1.f : 1.f);
        const auto right = *reinterpret_cast<const CVector*>(matrix);
        const auto stern = pos - forward * (20.64f * .85f);
        float surface;
        using Level = bool(__cdecl*)(float, float, float, float&, u8, CVector*);
        if (!reinterpret_cast<Level>(GetWaterLevel)(pos.x, pos.y, pos.z, surface, 0, nullptr) ||
            std::abs(pos.z - surface) > 1.25f)
            return false;
        reinterpret_cast<void(__thiscall*)(void*, CVector)>(AddBoatWakePoint)(vehicle, stern);
        const float intensity = std::clamp(speed * 11.f, .1f, 1.f);
        auto emit = WaterEmitter(surface, intensity);
        for (float side : {-1.f, 1.f})
        {
            const auto outward = right * side;
            emit(13, stern + outward * 4.8f, outward * 1.5f - forward, 2.5f, 2.4f);
            const auto bow = pos + forward * 18.9f + outward * 5.15f;
            emit(13, bow, outward * 1.3f - forward * 2.f, 1.8f, 1.4f);
            emit(1, bow, (outward * 2.8f - forward * 2.f + CVector{0, 0, 3.f}) * intensity, 1.2f, .54f);
        }
        return true;
    }

    void CBoat::ProcessWaterEffects(u8* vehicle, float timeStep)
    {
        using namespace sa::addr;
        const auto matrix = *reinterpret_cast<const u8* const*>(vehicle + PlaceableMatrix);
        if (!matrix || !IsInWater(vehicle) || !(timeStep > 0.f))
            return;
        const auto velocity = *reinterpret_cast<const CVector*>(vehicle + MoveSpeedOffset);
        const float speed = std::hypot(velocity.x, velocity.y);
        if (!(speed > .035f))
            return;
        // Distance-based emission at SA's physics scale. Limit each side to
        // one sample per frame, including the first update after a pause.
        m_fSprayDistance += speed * timeStep;
        if (m_fSprayDistance < .45f)
            return;
        m_fSprayDistance = std::fmod(m_fSprayDistance, .45f);
        const auto pos = *reinterpret_cast<const CVector*>(matrix + MatrixPosition);
        const auto right = *reinterpret_cast<const CVector*>(matrix);
        const auto forward = *reinterpret_cast<const CVector*>(matrix + 0x10);
        float surface;
        using Level = bool(__cdecl*)(float, float, float, float&, u8, CVector*);
        if (!reinterpret_cast<Level>(GetWaterLevel)(pos.x, pos.y, pos.z, surface, 0, nullptr) ||
            std::abs(pos.z - surface) > 1.25f)
            return;
        const float intensity = std::clamp(speed * 2.8f, .15f, 1.f);
        auto emit = WaterEmitter(surface, intensity);
        // Native prt_wake and prt_boatsplash at the two waterline contacts.
        for (float side : {-1.f, 1.f})
        {
            const auto outward = right * side;
            emit(13, pos - forward * 1.2f + outward * .32f, outward * .8f, .32f, .57f);
            const float phase = std::sin(float(*reinterpret_cast<unsigned*>(TimeInMilliseconds) % 10000) * .041f + side);
            const auto spray = outward * (3.7f + phase) - forward * 4.f + CVector{0.f, 0.f, 6.f + phase};
            emit(1, pos + forward * .2f + outward * .51f, spray * intensity, .8f, .38f);
        }
    }

    std::array<float, 3> CBoat::UpdateCentreOfMass(bool driver, int steer, int pitch, float timeStep)
    {
        // SLUS-21590 0x19C200 selects the JetSki subtype. Only this subtype
        // filters the rider axes at 0x19F728 and shifts its centre at 0x1A3150.
        const auto& centre = m_Profile.centre;
        if (!driver || m_Chassis != eChassis::JetSki || !m_Profile.lean)
        {
            m_fPitch = m_fSteer = 0.f;
            return centre;
        }
        if (std::isfinite(timeStep) && timeStep > 0.f)
        {
            const auto filter = [timeStep](float old, int input)
            {
                const float target = -float(std::clamp(input, -128, 128)) / 128.f;
                return std::clamp(old + (target - old) * timeStep * .2f, -1.f, 1.f);
            };
            m_fPitch = filter(m_fPitch, pitch);
            m_fSteer = filter(m_fSteer, steer);
        }
        const auto& lean = *m_Profile.lean;
        return {-(centre[0] + m_fSteer * lean[2]), centre[1] + m_fPitch * lean[m_fPitch < 0.f ? 0 : 1],
                centre[2]};
    }
} // namespace stories
