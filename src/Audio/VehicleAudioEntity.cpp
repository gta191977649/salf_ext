#include "Audio/VehicleAudioEntity.h"
#include <algorithm>
#include <cmath>
#include <istream>
#include <string>

namespace stories
{
    namespace
    {
        using Phase = eEnginePhase;
        using Kind = eEngineKind;
        using Layer = eVehicleLayer;
        constexpr float StepMs = 1000.f / 30.f;
        float Unit(float x)
        {
            return std::clamp(x, 0.f, 1.f);
        }

        // Bank zero is compacted differently in Liberty. Keep these indices
        // separate from the host bank slots and the per-vehicle near sets.
        struct tSpecialSamples
        {
            int boat, idle, wake, heliFar, heliFront, heliNear, heliRear, prop, propFar, train;
        };
        constexpr tSpecialSamples Liberty{17, 172, 18, 35, 36, 37, 38, 207, 207, 296};
        constexpr tSpecialSamples Vice{19, 152, 20, 38, 39, 40, 40, 185, 184, -1};

        bool Road(Kind kind)
        {
            return kind == Kind::Road || kind == Kind::Bike || kind == Kind::Hovercraft;
        }
        float RoadSpeed(float hz, float sampleRate, int bank)
        {
            return std::clamp(hz / (bank == 8 ? 2.f : 1.f) / sampleRate, .35f, 2.5f);
        }
        float PitchOffset(const tVehicleAudioParams& p)
        {
            return -15000.f * std::clamp(p.slope, -.2f, .2f);
        }
        float PullSpeed(int gear, const tVehicleAudioParams& p, int bank, const tVehicleAudioTuning& t)
        {
            const float hz = t.acceleration + t.gears[std::clamp(gear, 1, 5)] + PitchOffset(p);
            return RoadSpeed(hz, p.pullRate, bank);
        }
        float ReleaseSpeed(float load, const tVehicleAudioParams& p, int bank, const tVehicleAudioTuning& t)
        {
            return RoadSpeed(t.release + 5000.f * Unit((load - .05f) / .95f), p.releaseRate, bank);
        }
    } // namespace

    bool tVehicleAudioTuning::Read(std::istream& in, bool liberty)
    {
        std::string tag;
        int version;
        if (!(in >> tag >> version) || version != 1 || tag != (liberty ? "SLUS-21423" : "SLUS-21590"))
            return false;
        for (int& value : gears)
            if (!(in >> value) || value < -8000 || value > 12000)
                return false;
        if (!(in >> acceleration >> release >> idle >> freeRev) || !(in >> std::ws).eof())
            return false;
        for (int rate : {acceleration, release, idle, freeRev})
            if (rate < 8000 || rate > 48000)
                return false;
        return true;
    }
    float CVehicleAudioMixer::Near(float distance, float start, float end)
    {
        const float x = Unit((end - distance) / (end - start));
        return x * x * (3.f - 2.f * x);
    }
    void CVehicleAudioMixer::Add(tVehicleMix& mix, Layer layer, int sample, float gain, float speed,
                                 unsigned trigger)
    {
        if (sample >= 0 && gain > .002f && std::isfinite(speed))
            mix[unsigned(layer)] = {sample, Unit(gain), std::clamp(speed, .35f, 2.5f), trigger};
    }
    const char* CVehicleAudioEntity::Name(eEnginePhase phase)
    {
        constexpr const char* names[] = {"off",   "start",   "idle",     "pull",          "shift", "cruise",
                                         "lift",  "reverse", "free-rev", "coast",         "run",   "stop",
                                         "spool", "planing", "airborne", "powered-flight"};
        return names[unsigned(phase)];
    }
    tVehicleMix CVehicleAudioEntity::Process(const tVehicleAudioParams& p, const tVehicleAudio& v,
                                             const tVehicleAudioTuning& tuning, std::uint32_t now)
    {
        // Advance the envelope in source ticks. Never advance from render frame count.
        if (!m_Started || now - m_Time > 1000 || p.driver != m_Driver)
        {
            *this = {};
            m_Driver = p.driver;
            m_Started = true;
            // Timestamps are truncated to whole milliseconds. Count frame 33 as
            // tick 1 and frame 66 as tick 2, without accumulating rounding drift.
            m_Remainder = 29;
            m_Time = now;
            m_LastSpeed = p.speed;
            m_LastGear = p.gear;
            m_Gear = std::clamp(p.gear, 1, 5);
            Step(p, v, tuning);
        }
        m_Remainder += (now - m_Time) * 30;
        m_Time = now;
        while (m_Remainder >= 1000)
        {
            m_Remainder -= 1000;
            Step(p, v, tuning);
        }
        return Mix(p, v, tuning);
    }

    void CVehicleAudioEntity::Step(const tVehicleAudioParams& p, const tVehicleAudio& v,
                                   const tVehicleAudioTuning& tuning)
    {
        const float velocity = std::abs(p.speed);
        const float gas = Unit(std::abs(p.throttle));
        const float speed = Unit(velocity / std::max(.01f, p.maxSpeed));
        const float gearRange = p.gearHigh - p.gearLow;
        const float relative = gearRange > .001f ? Unit((velocity - p.gearLow) / gearRange) : speed;
        // A brief suspension rebound must not restart the acceleration sample.
        if (p.running && gas > .05f && (p.slipping || !p.contact))
            m_SlipTicks = std::min(5u, m_SlipTicks + 1);
        else if (m_SlipTicks)
            --m_SlipTicks;
        const bool slipping = m_SlipTicks >= 3 || (m_Phase == Phase::FreeRev && m_SlipTicks);
        const float acceleration = Unit((velocity - std::abs(m_LastSpeed)) * 40.f);
        const float target =
            Unit(gas * (.8f + .5f * p.slope) + acceleration * .2f + .15f * relative - p.brake * .25f);
        const bool powered = p.running && p.health > 0;
        m_Load += ((powered ? target : 0.f) - m_Load) * (gas > m_Load ? .32f : .14f);
        const float rev = Road(p.kind)
                              ? (slipping ? gas : Unit(relative * .65f + gas * .35f))
                              : (p.kind == Kind::Helicopter ? Unit(p.rotor) : Unit(.55f * gas + .65f * speed));
        m_Rpm += ((powered ? rev : 0.f) - m_Rpm) * (p.kind == Kind::Helicopter ? .075f : .2f);
        const auto previous = m_Phase;
        const bool pressed = gas > .05f && p.brake < .2f;
        const bool shift = m_LastGear > 0 && p.gear > 0 && p.gear != m_LastGear;
        const auto finish = [&](eEnginePhase phase)
        {
            m_Phase = phase;
            m_Ticks = phase == previous ? m_Ticks + 1 : 0;
            m_LastGear = p.gear;
            m_Pressed = pressed && powered;
            m_LastSpeed = p.speed;
        };
        m_LiftTime = std::max(0.f, m_LiftTime - StepMs);
        if (!powered)
        {
            m_LiftTime = 0;
            finish(m_Rpm > .04f && !Road(p.kind) ? Phase::Stop : Phase::Off);
            return;
        }
        if (!Road(p.kind))
        {
            if (previous == Phase::Off || (previous == Phase::Start && m_Ticks < 5))
                finish(Phase::Start);
            else if (p.kind == Kind::Helicopter)
                finish(m_Rpm < .7f ? Phase::Spool : Phase::PoweredFlight);
            else if (p.kind == Kind::Plane && m_Rpm > .65f)
                finish(Phase::PoweredFlight);
            else if ((p.kind == Kind::Boat || p.kind == Kind::JetSki) && !p.water && speed > .1f)
                finish(Phase::Airborne);
            else if ((p.kind == Kind::Boat || p.kind == Kind::JetSki) && p.water &&
                     speed > (previous == Phase::Planing ? .22f : .32f))
                finish(Phase::Planing);
            else
                finish(rev > .04f || velocity > .01f ? Phase::Run : Phase::Idle);
            return;
        }
        if (!p.driver)
        {
            finish(velocity > .02f || pressed ? Phase::Run : Phase::Idle);
            return;
        }
        if (pressed)
            m_LiftTime = 0;
        if (p.speed < -.015f || p.throttle < -.05f)
        {
            m_LiftTime = 0;
            finish(Phase::Reverse);
            return;
        }
        if (!pressed)
        {
            if (m_Pressed && previous != Phase::Reverse && p.releaseMs > 40 && m_Load > .08f)
            {
                ++m_Lift;
                m_ReleaseGas = m_Load;
                m_LiftTime = p.releaseMs / ReleaseSpeed(m_Load, p, v.bank, tuning);
            }
            m_Gear = std::clamp(p.gear, 1, 5);
            finish(m_LiftTime > 0 ? Phase::Lift
                   : velocity > .02f
                       ? Phase::Coast
                       : (previous == Phase::Off || (previous == Phase::Start && m_Ticks < 4) ? Phase::Start
                                                                                              : Phase::Idle));
            return;
        }
        const bool gearbox = p.pullMs >= 40.f && v.bank != 21 && (p.liberty || v.bank != 15);
        if (gearbox && (shift || (previous == Phase::Shift && m_Ticks < 2)))
        {
            if (shift)
            {
                m_Gear = std::clamp(p.gear, 1, 5);
                m_PullTime = 0;
                m_SlipTicks = 0;
            }
            finish(Phase::Shift);
            return;
        }
        if (slipping ||
            (velocity < .009f && (previous == Phase::FreeRev || (previous == Phase::Pull && m_Ticks >= 8))))
        {
            finish(Phase::FreeRev);
            return;
        }
        if (!gearbox)
        {
            finish(Phase::Cruise);
            return;
        }
        if (previous == Phase::Pull)
            m_PullTime += StepMs * PullSpeed(m_Gear, p, v.bank, tuning);
        const bool complete = previous == Phase::Pull && m_PullTime >= std::max(50.f, p.pullMs - 1000.f);
        const int last = std::clamp(p.gears - 1, 1, 5);
        if (complete && m_Gear < last && velocity > .02f)
        {
            ++m_Gear;
            m_PullTime = 0;
            finish(Phase::Shift);
            return;
        }
        if (complete || (previous == Phase::Cruise && (speed > .55f || m_Gear >= last)))
        {
            finish(velocity < .01f ? Phase::FreeRev : Phase::Cruise);
            return;
        }
        if (previous != Phase::Pull)
        {
            if (previous != Phase::Shift)
                m_Gear = std::clamp(p.gear, 1, 5);
            ++m_Pull;
            m_PullTime = 0;
        }
        finish(Phase::Pull);
    }

    tVehicleMix CVehicleAudioEntity::Mix(const tVehicleAudioParams& p, const tVehicleAudio& v,
                                         const tVehicleAudioTuning& t) const
    {
        tVehicleMix mix{};
        if (m_Phase == Phase::Off)
            return mix;
        const auto& s = p.liberty ? Liberty : Vice;
        const auto add = [&](Layer layer, int sample, float gain, float speed, unsigned trigger = 0)
        { CVehicleAudioMixer::Add(mix, layer, sample, gain, speed, trigger); };
        const float near = CVehicleAudioMixer::Near(p.distance, 8, 42);
        const float speed = Unit(std::abs(p.speed) / std::max(.01f, p.maxSpeed));
        const float rev = m_Rpm;
        const float level = m_Phase == Phase::Stop    ? rev
                            : m_Phase == Phase::Start ? .25f + .125f * m_Ticks
                            : m_Phase == Phase::Spool ? .3f + rev
                                                      : 1.f;
        if (p.kind == Kind::RC)
        {
            add(Layer::Base, v.first, level * (1.f - .8f * rev), .85f + .65f * rev);
            if (v.bank == 17)
                add(Layer::Near, v.first + 1, rev, .8f + .7f * rev);
        }
        else if (p.kind == Kind::Helicopter)
        {
            const float rotor = std::max(.15f, rev);
            const bool dedicated = v.bank == 30 && v.count == 4;
            add(Layer::Base, s.heliFar, level * (1.f - .8f * near), rotor);
            add(Layer::Near, dedicated ? v.first : s.heliFront, level * near * .8f, rotor);
            add(Layer::Detail, dedicated ? v.first + 1 : s.heliNear, level * near * .65f,
                rotor * (.98f + .08f * m_Load));
            if (dedicated)
                add(Layer::Lift, v.first + 3, level * near * .4f, rotor);
            else if (s.heliRear != s.heliNear)
                add(Layer::Lift, s.heliRear, level * near * .35f, rotor);
        }
        else if (p.kind == Kind::Plane)
        {
            const bool dedicated = v.bank == 35 && v.count == 5;
            if (!dedicated && s.propFar == s.prop)
                add(Layer::Base, s.prop, level, .7f + .6f * rev);
            else
            {
                add(Layer::Base, dedicated ? v.first + 4 : s.propFar, level * (1.f - .85f * near),
                    .7f + .5f * rev);
                add(Layer::Near, dedicated ? v.first + 1 : s.prop, level * near, .6f + .8f * rev);
            }
            if (dedicated)
            {
                add(Layer::Detail, v.first + 2, level * near * m_Load, .75f + .55f * rev);
                if (m_Phase == Phase::PoweredFlight)
                    add(Layer::Lift, v.first + 3, near * Unit((rev - .65f) * 2.f), .85f + .3f * rev);
            }
        }
        else if (p.kind == Kind::Train)
            add(Layer::Base, s.train, level * Unit(speed * 3.f), .55f + speed);
        else if (p.kind == Kind::Boat || p.kind == Kind::JetSki || p.kind == Kind::Ferry)
        {
            const float pitch = p.kind == Kind::JetSki ? 1.2f : p.kind == Kind::Ferry ? .7f : 1.f;
            add(Layer::Base, s.idle, level * (1.f - .8f * rev), pitch * (.9f + .25f * rev));
            add(Layer::Near, s.boat, level * Unit(rev * 1.6f),
                pitch * (.72f + .85f * rev + (m_Phase == Phase::Airborne ? .15f : 0.f)));
            if (p.water)
                add(Layer::Detail, s.wake, near * speed * (m_Phase == Phase::Planing ? 1.f : .45f),
                    .7f + .5f * speed);
        }
        else
        {
            const float damage = p.health < 400 ? .85f : 1.f;
            const float weight = p.driver ? near : 0.f;
            const float running = Unit(std::max(speed * 5.f, m_Load * 1.8f));
            float idle = (1.f - running) * (1.f + 10000.f * m_Load / t.idle);
            const float farPitch =
                (14000.f + 1200.f * std::max(0, p.gear) + 18000.f * Unit(.6f * m_Load + .4f * rev)) /
                t.acceleration;
            float far = running * (1.f - weight);
            if (m_Phase == Phase::Pull)
                add(Layer::Near, v.first, weight * damage, PullSpeed(m_Gear, p, v.bank, t), m_Pull);
            else if (m_Phase == Phase::Cruise && p.cruiseLoop)
                add(Layer::Near, v.first + 1, weight * damage,
                    RoadSpeed((!p.liberty && v.bank == 15 ? 4270.f : float(t.acceleration)) +
                                  27.f * std::min(300u, m_Ticks) + PitchOffset(p),
                              p.cruiseRate, v.bank));
            else if (m_Phase == Phase::FreeRev || m_Phase == Phase::Reverse || m_Phase == Phase::Shift)
            {
                far = std::max(.45f, running);
            }
            else if (m_Phase == Phase::Cruise)
                far = running;
            else if (m_Phase == Phase::Coast || m_Phase == Phase::Lift)
                idle = std::max(idle, .7f);
            if (m_Phase == Phase::Lift)
                add(Layer::Lift, v.first + 2, weight * Unit(m_ReleaseGas * 1.7f),
                    ReleaseSpeed(m_ReleaseGas, p, v.bank, t), m_Lift);
            if (p.kind == Kind::Hovercraft)
                far = std::max(far, .65f * idle); // This bank has a 5 ms idle placeholder.
            else
                add(Layer::Base, v.idle, Unit(idle) * damage,
                    RoadSpeed(t.idle + 10000.f * m_Load, p.idleRate, v.bank));
            const float rate = m_Phase == Phase::Shift ? .8f
                               : m_Phase == Phase::FreeRev
                                   ? RoadSpeed(t.freeRev + 25000.f * m_Load, p.revRate, v.bank)
                                   : farPitch;
            add(Layer::Detail, v.rev, far * damage, rate);
        }
        return mix;
    }
} // namespace stories
