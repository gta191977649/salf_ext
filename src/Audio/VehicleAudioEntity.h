#pragma once
#include <array>
#include <cstdint>
#include <iosfwd>

namespace stories
{
    struct tVehicleAudioTuning
    {
        std::array<int, 6> gears{};
        int acceleration{}, release{}, idle{}, freeRev{};
        bool Read(std::istream& input, bool liberty);
    };
    struct tVehicleAudio
    {
        int rev{}, idle{}, bank{}, first{}, count{}, horn{}, hornRate{}, siren{}, sirenRate{};
        int door = -1;
    };
    enum class eEngineKind
    {
        Road,
        Bike,
        Boat,
        JetSki,
        Helicopter,
        Plane,
        Train,
        RC,
        Hovercraft,
        Ferry
    };
    enum class eEnginePhase
    {
        Off,
        Start,
        Idle,
        Pull,
        Shift,
        Cruise,
        Lift,
        Reverse,
        FreeRev,
        Coast,
        Run,
        Stop,
        Spool,
        Planing,
        Airborne,
        PoweredFlight
    };
    struct tVehicleAudioParams
    {
        eEngineKind kind{};
        bool liberty{}, driver{}, running{}, contact{true}, slipping{}, water{};
        int gear{}, gears{};
        float throttle{}, brake{}, speed{}, maxSpeed{}, gearLow{}, gearHigh{}, slope{}, distance{}, rotor{},
            health{1000};
        float pullMs{}, releaseMs{};
        float pullRate{22050}, cruiseRate{22050}, releaseRate{19000}, idleRate{22050}, revRate{22050};
        bool cruiseLoop{};
    };
    enum class eVehicleLayer : unsigned
    {
        Base,
        Near,
        Lift,
        Detail,
        Count
    };
    struct tVehicleVoice
    {
        int sample{-1};
        float gain{}, speed{1};
        unsigned trigger{};
    };
    using tVehicleMix = std::array<tVehicleVoice, unsigned(eVehicleLayer::Count)>;
    class CVehicleAudioMixer
    {
    public:
        static float Near(float distance, float start, float end);
        static void Add(tVehicleMix& mix, eVehicleLayer layer, int sample, float gain, float speed,
                        unsigned trigger = 0);
    };
    class CVehicleAudioEntity
    {
    public:
        tVehicleMix Process(const tVehicleAudioParams& p, const tVehicleAudio& v,
                            const tVehicleAudioTuning& tuning, std::uint32_t now);
        eEnginePhase Phase() const
        {
            return m_Phase;
        }
        int Gear() const
        {
            return m_Gear;
        }
        float Load() const
        {
            return m_Load;
        }
        static const char* Name(eEnginePhase phase);

    private:
        void Step(const tVehicleAudioParams& p, const tVehicleAudio& v, const tVehicleAudioTuning& tuning);
        tVehicleMix Mix(const tVehicleAudioParams& p, const tVehicleAudio& v,
                        const tVehicleAudioTuning& tuning) const;
        eEnginePhase m_Phase{};
        std::uint32_t m_Time{}, m_Remainder{};
        bool m_Started{}, m_Pressed{}, m_Driver{};
        int m_Gear{1}, m_LastGear{};
        unsigned m_Ticks{}, m_Pull{}, m_Lift{}, m_SlipTicks{};
        float m_Load{}, m_Rpm{}, m_PullTime{}, m_LiftTime{}, m_ReleaseGas{}, m_LastSpeed{};
    };
} // namespace stories
