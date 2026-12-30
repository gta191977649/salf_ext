#include "Platform/SA/PlayerRules.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/Addresses.h"
#include <array>
#include <cstring>

namespace stories::sa
{
    namespace
    {
        template<class Fn> Fn BoundCall(uintptr_t site)
        {
            if (*reinterpret_cast<const u8*>(site) != 0xE8)
                host::Stop("Missing player rule call");
            uint32_t relative;
            std::memcpy(&relative, reinterpret_cast<void*>(site + 1), sizeof(relative));
            return reinterpret_cast<Fn>(site + 5 + relative);
        }
    }

    void CPlayerRules::Test()
    {
        static const bool enabled = []
        {
            char flag[2]{};
            return GetEnvironmentVariableA("STORIES_RULES_TEST", flag, sizeof(flag)) == 1 && flag[0] == '1';
        }();
        if (!enabled)
            return;

        auto* ped = *reinterpret_cast<void**>(addr::PlayerPed);
        const int session = Active() ? host::packId : 0;
        static int previous = -1;
        static unsigned frames;
        if (previous != session || !ped)
        {
            frames = 0;
            previous = session;
        }
        if (!ped || (!session && (host::selected || host::lcsSelected)))
            return;
        if (++frames != 15 && frames % 600)
            return;

        const auto level = BoundCall<u8(__thiscall*)(void*, int)>(SkillCall);
        const auto pistol = level(ped, 22);
        auto* threads = *reinterpret_cast<void**>(ActiveScripts);
        const auto hours = reinterpret_cast<const uint16_t*>(addr::PlayerPed + HoursWithoutFood);
        if (!session)
        {
            host::LogLine("RULES native skill=%u hunger=%u threads=%p", pistol, *hours, threads);
            return;
        }
        // Invoke the same calls as the engine. No clock changes, forced
        // starvation, script writes, simulated hits on entities or save edits.
        std::array<float, 82> stats;
        std::array<uint32_t, 16> counters;
        std::memcpy(stats.data(), reinterpret_cast<const void*>(FloatStats), sizeof(stats));
        std::memcpy(counters.data(), reinterpret_cast<const void*>(TrainingCounters), sizeof(counters));
        const auto initial = *hours;
        const auto hit = BoundCall<void(__cdecl*)(int)>(HitCall);
        const auto sprint = BoundCall<void(__cdecl*)()>(SprintCall);
        const auto hunger = BoundCall<void(__thiscall*)(void*)>(HungerCall);
        bool standard = true;
        for (int weapon = 22; weapon <= 32; ++weapon)
        {
            standard &= level(ped, weapon) == 1;
            hit(weapon);
            sprint();
            hunger(reinterpret_cast<void*>(addr::PlayerPed));
        }
        const auto panel = BoundCall<int16_t(__thiscall*)(void*, void*)>(VitalCall)(
            reinterpret_cast<void*>(addr::PadState), ped);
        const bool stable = initial == *hours &&
            !std::memcmp(stats.data(), reinterpret_cast<const void*>(FloatStats), sizeof(stats)) &&
            !std::memcmp(counters.data(), reinterpret_cast<const void*>(TrainingCounters), sizeof(counters));
        host::LogLine("RULES pack=%d frame=%u standard=%d hunger=%u stable=%d panel=%d threads=%p %s",
                      session, frames, standard, *hours, stable, panel, threads,
                      standard && stable && !panel && !threads ? "PASS" : "FAIL");
    }
}
