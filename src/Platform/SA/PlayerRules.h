#pragma once
#include <array>
#include <cstdint>
#include <map>

namespace stories
{
    class CWorld;
}

namespace stories::sa
{
    class CPlayerRules
    {
    public:
        CPlayerRules() = default;
        CPlayerRules(const CPlayerRules&) = delete;
        CPlayerRules& operator=(const CPlayerRules&) = delete;
        ~CPlayerRules();
        void Preserve(uintptr_t address);
        uint8_t MaxHealth() const;
        uint8_t MaxArmour() const;
        void SetMaxHealth(uint8_t value);
        void SetMaxArmour(uint8_t value);
        void SetUnlimitedBreath(bool enabled);

        void Confiscate(CWorld& world, const uint8_t* ped);
        int WeaponsToReturn() const { return m_nConfiscated; }
        bool ReturnWeapons(CWorld& world);

        static void Install();
        static bool Active();
        static void Test();

    private:
        struct tWeapon
        {
            int source, type, ammo;
        };
        std::array<tWeapon, 13> m_Confiscated{};
        int m_nConfiscated = 0;
        std::map<uintptr_t, uint8_t> m_Previous;
        // US 1.0 callers also exercised by the in-game isolation probe.
        static constexpr uintptr_t ScriptCall = 0x46A21B, HungerCall = 0x5700F0, SkillCall = 0x5E6592;
        static constexpr uintptr_t HitCall = 0x73B853, SprintCall = 0x60B2F0, VitalCall = 0x58FC24;
        static constexpr uintptr_t FloatStats = 0xB79380, TrainingCounters = 0xB794D8;
        static constexpr uintptr_t ActiveScripts = 0xA8B42C;
        static constexpr unsigned HoursWithoutFood = 0x144;
    };
}
