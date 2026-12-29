#pragma once
namespace stories
{
    // The source rate describes the data, never the rate at which SA renders.
    class CCutsceneClock
    {
    public:
        static constexpr double SamplesPerSecond = 60.;
        void Reset(double audioMs);
        double Advance(double elapsedMs, double audioMs, bool finished);

    private:
        double m_TimeMs = 0., m_PreviousInterval = 0.;
    };
} // namespace stories
