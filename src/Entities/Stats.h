#pragma once
#include <array>
#include <cstdint>

namespace stories
{
    namespace scm
    {
        struct tScriptCommand;
    }

    struct tCourseTimes
    {
        int time{}, lap{};
        bool operator==(const tCourseTimes&) const = default;
    };

    // SLUS-21590 0x289E50..0x28A264 initializes standalone times and race positions to INT_MAX.
    // Indexed times, including the single GTRIAL course, start at zero.
    struct tActivityStats
    {
        uint32_t livesSaved{}, criminalsCaught{}, firesExtinguished{};
        std::array<uint32_t, 6> empireJobs{};
        int ambulance{}, vigilante{}, fire{}, airAmbulance{}, viceSights{}, fireCopter{}, beachPatrol{};
        int drivingRangeScore{}, crashDamage{}, rushDamage{}, rangeScore{}, rangeAccuracy{};
        float facePlant{}, drivingRangeDistance{}, dHoop{}, bHoop{}, qtHoop{}, gHoop{};
        int mall = INT32_MAX, harborHover = INT32_MAX, haitiHover = INT32_MAX, crimsOnWings = INT32_MAX;
        int pcjTown = INT32_MAX, pcjPoint = INT32_MAX, pcjDock = INT32_MAX, pcjPark = INT32_MAX;
        int mvRace = INT32_MAX, mvRace2 = INT32_MAX, skywolf = INT32_MAX, airRace2 = INT32_MAX;
        int shootingRange = INT32_MAX;
        std::array<tCourseTimes, 8> watersports{}, bTrial{};
        std::array<tCourseTimes, 12> dTrial{};
        std::array<tCourseTimes, 4> qtTrial{};
        std::array<tCourseTimes, 9> turismo{};
        tCourseTimes gTrial;
        std::array<int, 9> positions{};

        tActivityStats();
        bool ProcessCommand(const scm::tScriptCommand& command);
        bool operator==(const tActivityStats&) const = default;
    };
} // namespace stories
