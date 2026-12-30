#include "Platform/SA/PlayerRules.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include <utility>

namespace stories::sa
{
    // Rewards survive mission cleanup. Save the original host rule once per
    // world, including when the resident SCM re-applies a previously won perk.
    void CPlayerRules::Preserve(uintptr_t address)
    {
        m_Previous.try_emplace(address, *reinterpret_cast<const uint8_t*>(address));
    }

    CPlayerRules::~CPlayerRules()
    {
        for (const auto& [address, original] : m_Previous)
            *reinterpret_cast<uint8_t*>(address) = original;
    }

    uint8_t CPlayerRules::MaxHealth() const
    {
        return *reinterpret_cast<const uint8_t*>(addr::MaxHealth);
    }

    uint8_t CPlayerRules::MaxArmour() const
    {
        return *reinterpret_cast<const uint8_t*>(addr::MaxArmour);
    }

    void CPlayerRules::SetMaxHealth(uint8_t value)
    {
        Preserve(addr::MaxHealth);
        *reinterpret_cast<uint8_t*>(addr::MaxHealth) = value;
    }

    void CPlayerRules::SetMaxArmour(uint8_t value)
    {
        Preserve(addr::MaxArmour);
        *reinterpret_cast<uint8_t*>(addr::MaxArmour) = value;
    }

    void CPlayerRules::SetUnlimitedBreath(bool enabled)
    {
        // CPlayerPed::HandlePlayerBreath consults this byte before draining
        // air. Leave the current meter and unrelated stamina rules untouched.
        Preserve(addr::InfiniteOxygen);
        *reinterpret_cast<bool*>(addr::InfiniteOxygen) = enabled;
    }

    bool CPlayerRules::Active()
    {
        // The MPACK boot thread writes the marker and terminates before
        // BootstrapPlayer commits the session. A menu selection is too early.
        return host::booted && (host::selected || host::lcsSelected);
    }

    namespace
    {
        using namespace host;
        using Script = int8_t(__thiscall*)(void*);
        using Hunger = void(__thiscall*)(void*);
        using VitalStats = int16_t(__thiscall*)(void*, void*);
        Script processThread;
        Hunger processHunger;
        VitalStats showStats;

        int8_t __fastcall ProcessThread(void* thread, void*)
        {
            // Only the active-list iterator in CTheScripts::Process.
            // Leave script services and the translator's ProcessOneCommand intact.
            return CPlayerRules::Active() ? 1 : processThread(thread); // OR_WAIT
        }

        void __fastcall HungerTick(void* info, void*)
        {
            if (!CPlayerRules::Active())
                processHunger(info);
        }

        int16_t __fastcall VitalPanel(void* pad, void*, void* ped)
        {
            return CPlayerRules::Active() ? 0 : showStats(pad, ped);
        }

        // Each call site can have its own SALF target. Keep the full original
        // signature and destination for every other title.
        template<uintptr_t Site, class... Args> struct tTraining
        {
            static inline void(__cdecl* original)(Args...);
            static void __cdecl Update(Args... args)
            {
                if (!CPlayerRules::Active())
                    original(args...);
            }
            static void Install(uintptr_t target)
            {
                original = reinterpret_cast<decltype(original)>(OriginalCall(Site, target));
                Branch(Site, uintptr_t(&Update), 0xE8);
            }
        };

        template<uintptr_t Site> struct tSkill
        {
            static inline u8(__thiscall* original)(void*, int);
            static u8 __fastcall Level(void* ped, void*, int weapon)
            {
                // Use the standard animation and weapon table, independent
                // of CJ's experience. Preserve NPC and police weapon settings.
                if (CPlayerRules::Active() && ped && ped == *reinterpret_cast<void**>(addr::PlayerPed))
                    return 1;
                return original(ped, weapon);
            }
            static void Install()
            {
                original = reinterpret_cast<decltype(original)>(OriginalCall(Site, 0x5E3B60));
                Branch(Site, uintptr_t(&Level), 0xE8);
            }
        };
    }

    void CPlayerRules::Install()
    {
        using namespace host;
        processThread = reinterpret_cast<Script>(OriginalCall(ScriptCall, 0x469F00));
        processHunger = reinterpret_cast<Hunger>(OriginalCall(HungerCall, 0x56E610));
        showStats = reinterpret_cast<VitalStats>(OriginalCall(VitalCall, 0x5408B0));
        Branch(ScriptCall, uintptr_t(&ProcessThread), 0xE8);
        Branch(HungerCall, uintptr_t(&HungerTick), 0xE8);
        Branch(VitalCall, uintptr_t(&VitalPanel), 0xE8);

        // CPed::GetWeaponSkill(active) delegates through SkillCall. The
        // weapon-specific overload also has direct callers in combat and AI.
        []<uintptr_t... Sites>(std::index_sequence<Sites...>) { (tSkill<Sites>::Install(), ...); }(
            std::index_sequence<SkillCall, 0x55B4E4, 0x5E8899, 0x5E88F3, 0x609780, 0x60979C, 0x609F8B,
                                0x60C130, 0x73AEC5, 0x73B4D6, 0x73DB55, 0x73FB50, 0x74235A>{});

        // Suppress training at its source. Never freeze the whole CStats
        // array, player health, breath, stamina consumption or mission counters.
        tTraining<HitCall, int>::Install(0x55CEB0);
        tTraining<SprintCall>::Install(0x55C660);
        tTraining<0x60B390>::Install(0x55C6F0);                  // running
        tTraining<0x6C19E1, bool, void*>::Install(0x55C780);   // cycling
        tTraining<0x68A1A7, bool, bool>::Install(0x55C990);    // swimming
        tTraining<0x55CFAC, unsigned>::Install(0x55C470);      // fighting
        tTraining<0x57143F, void*>::Install(0x55CD60);         // motorbike
        tTraining<0x57144F, void*>::Install(0x55CD60);
        tTraining<0x571482, void*>::Install(0x55CAC0);         // driving
        tTraining<0x571492, void*>::Install(0x55CAC0);
        tTraining<0x5713CB, void*>::Install(0x55CC00);         // flying
        tTraining<0x5713DB, void*>::Install(0x55CC00);
        tTraining<0x4420BE>::Install(0x55CFC0);                // respawn
        tTraining<0x456610, unsigned>::Install(0x55D030);      // health training
        tTraining<0x55C34A, unsigned>::Install(0x55D030);
        tTraining<0x442ADA, u8>::Install(0x55BC50);            // respect
        tTraining<0x573383, u8>::Install(0x55BC50);
        tTraining<0x442ADF>::Install(0x55BF20);                // sex appeal
        // Darkel and gang wars award respect directly, outside the daily update.
        tTraining<0x43DCFC, uint16_t, float>::Install(0x55C180);
        tTraining<0x43DD10, uint16_t, float>::Install(0x55C180);
        tTraining<0x44647C, uint16_t, float>::Install(0x55C180);
        tTraining<0x43D253, uint16_t, float>::Install(0x559FA0);
        tTraining<0x43DD30, uint16_t, float>::Install(0x559FA0);
        tTraining<0x446C4F, uint16_t, float>::Install(0x559FA0);
        tTraining<0x446D6D, uint16_t, float>::Install(0x559FA0);
        // Only the native stat notification channel, never general help or GameText.
        tTraining<0x55BA3C, u8, uint16_t, float, float>::Install(0x588D40);
        tTraining<0x55BA5B, u8, uint16_t, float, float>::Install(0x588D40);
        tTraining<0x55BA93, u8, uint16_t, float, float>::Install(0x588D40);
    }
}
