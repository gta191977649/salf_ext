#include "Cutscenes/CutsceneClock.h"
#include <algorithm>
#include <cmath>
namespace stories
{
    void CCutsceneClock::Reset(double audioMs)
    {
        m_TimeMs = audioMs;
        m_PreviousInterval = 0.;
    }

    double CCutsceneClock::Advance(double elapsedMs, double audioMs, bool finished)
    {
        // waveOut can report a whole buffer at once. Resolve subframes with
        // elapsed time and steer back to audio in real seconds, independent of FPS.
        // Pair adjacent intervals to cancel short/long bursts from queued presents.
        double dt = m_PreviousInterval > 0. ? (elapsedMs + m_PreviousInterval) * .5 : elapsedMs;
        double predicted = m_TimeMs + dt;
        double error = audioMs - predicted;
        // Some scenes have silent camera tails after the final audio sample.
        if (finished)
            Reset(std::max(predicted, audioMs));
        else if (elapsedMs > 80. || std::abs(error) > 60.)
            Reset(std::max(m_TimeMs, audioMs));
        else
        {
            double correction = error * (1. - std::exp(-dt / 200.));
            m_TimeMs = std::max(m_TimeMs, predicted + correction);
            m_PreviousInterval = elapsedMs;
        }
        return m_TimeMs * SamplesPerSecond / 1000.;
    }
} // namespace stories
