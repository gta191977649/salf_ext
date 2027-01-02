#pragma once
#include "Core/Story.h"
#include <optional>
namespace stories
{
    struct tBoatProfile
    {
        std::array<float, 14> dynamics{};
        std::optional<std::array<float, 3>> lean;
        std::array<float, 3> centre{};
        std::array<float, 7> suspension{};
        unsigned submerged{};
        float buoyancy{};
    };

    struct tHandlingData
    {
        std::array<float, 3> centre{};
        std::array<float, 7> suspension{};
        float drag{}, seat{};
        unsigned submerged{}, abs{}, value{}, modelFlags{}, handlingFlags{}, front{}, rear{};
        std::optional<std::array<float, 15>> bike;
        std::optional<std::array<float, 18>> flight;
        bool hasDynamics{}, useSourceFlags{};
        float mass, turn, acceleration, inertia, maxSpeed, flatSpeed, reverse;
        float brake, brakeBias, steer, loss, bias, traction, collision;
        int drive, engine, gears;
        std::array<float, 18> ratios{};
        bool useCompiledGears{};
        std::optional<tBoatProfile> boat;
    };

    class CHandlingDataMgr
    {
    public:
        static std::map<int, tHandlingData> Load(const fs::path& path, eStory game, const fs::path& root = {});
    };
} // namespace stories
