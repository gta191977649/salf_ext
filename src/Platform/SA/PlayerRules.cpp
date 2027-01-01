#include "Platform/SA/PlayerRules.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Core/Game.h"
#include "Core/FileMgr.h"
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

    // SLUS 0x255DE0 replaces the previous list only on a paid restart.
    // Walk SA's actual slots, keeping the VCS identity of shared actions.
    void CPlayerRules::Confiscate(CWorld& world, const uint8_t* ped)
    {
        const int actor = world.m_Player.m_nActor;
        m_nConfiscated = 0;
        for (int i = 0; i < int(m_Confiscated.size()); ++i)
        {
            const auto* slot = ped + addr::PedWeapons + addr::WeaponSize * i;
            const int type = *reinterpret_cast<const int*>(slot);
            const int ammo = *reinterpret_cast<const int*>(slot + addr::WeaponTotalAmmo);
            if (type > 0 && ammo > 0)
                m_Confiscated[m_nConfiscated++] = {world.m_ModelInfo.WeaponSource(actor, type, i), type, ammo};
        }
        world.m_ModelInfo.m_Elements.ReleaseInventory(actor);
    }

    bool CPlayerRules::ReturnWeapons(CWorld& world)
    {
        const int actor = world.m_Player.m_nActor;
        if (m_nConfiscated && !world.IsPedValid(actor))
            return false;
        for (int i = 0; i < m_nConfiscated; ++i)
        {
            const auto& item = m_Confiscated[i];
            if (CWeapon::Resolve(world.m_ScriptEngine, world.m_ModelInfo, item.source) != item.type)
                return false;
        }
        while (m_nConfiscated)
        {
            const auto item = m_Confiscated[0];
            world.m_ScriptEngine.ExecuteCommand(COMMAND_GIVE_WEAPON_TO_CHAR, actor, item.type, item.ammo);
            if (world.m_ModelInfo.RecordWeapon(actor, item.type, item.source) < 0)
                return false;
            --m_nConfiscated;
            std::move(m_Confiscated.begin() + 1, m_Confiscated.begin() + 1 + m_nConfiscated, m_Confiscated.begin());
            world.m_ModelInfo.RefreshWeapon(actor, item.source);
        }
        return true;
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

        // The SA mainland borders overlap Liberty City. Ignore only SA's
        // geographic check, preserving crimes, wanted limits and SCM changes.
        template<uintptr_t Site> struct tForbiddenTerritories
        {
            static inline void(__cdecl* original)(bool);
            static void __cdecl Check(bool immediately)
            {
                if (!CPlayerRules::Active() || !host::lcsSelected)
                    original(immediately);
            }
            static void Install()
            {
                original = reinterpret_cast<decltype(original)>(OriginalCall(Site, 0x441770));
                Branch(Site, uintptr_t(&Check), 0xE8);
            }
        };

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

        // Hook the two calls to CPed::ClearWeapons inside CGameLogic::Update.
        // Free restarts bypass these calls. Scripted inventory clears must also
        // leave the buyback list untouched.
        template<uintptr_t Site> struct tRestartPenalty
        {
            static inline void(__thiscall* original)(void*);
            static void __fastcall Apply(void* ped, void*)
            {
                const auto& game = Current();
                if (CPlayerRules::Active() && game && !game->m_bStopped && game->m_pWorld &&
                    game->m_pWorld->IsVcs() && ped && ped == *reinterpret_cast<void**>(addr::PlayerPed))
                {
                    auto& world = *game->m_pWorld;
                    world.m_PlayerRules.Confiscate(world, static_cast<const u8*>(ped));
                    game->m_Output << "WEAPONS confiscated count=" << world.m_PlayerRules.WeaponsToReturn() << "\n";
                }
                original(ped);
            }
            static void Install()
            {
                original = reinterpret_cast<decltype(original)>(OriginalCall(Site, 0x5E6320));
                Branch(Site, uintptr_t(&Apply), 0xE8);
            }
        };

        // These US 1.0 call pairs query the owner's skill and immediately
        // fetch the matching CWeaponInfo. Each consumer gets its own copy.
        // Fire, raycast and impact may nest, even for the same weapon type.
        template<uintptr_t Site, bool Driver = false> struct tWeaponLookup
        {
            static inline u8* (__cdecl* original)(int, int);
            static inline const u8* owner;
            alignas(4) static inline std::array<u8, 0x70> profile;

            static u8* __cdecl Lookup(int type, int skill)
            {
                using namespace addr;
                const u8* ped = Driver ? *reinterpret_cast<const u8**>(PlayerPed) : std::exchange(owner, nullptr);
                auto base = original(type, skill);
                const auto& game = Current();
                if (!ped || !base || !CPlayerRules::Active() || !game || game->m_bStopped || !game->m_pWorld)
                    return base;
                auto& models = game->m_pWorld->m_ModelInfo;
                const int actor = reinterpret_cast<int(__cdecl*)(const void*)>(GetPedReference)(ped);
                const int slot = *reinterpret_cast<const int*>(base + WeaponSlot);
                if (unsigned(slot) >= 13 || *reinterpret_cast<const int*>(ped + PedWeapons + slot * WeaponSize) != type)
                    return base;
                // A native grant may have no script element. Resolve it only
                // when this title maps the action to exactly one weapon.
                const int source = models.WeaponSource(actor, type, slot);
                const auto found = models.m_SourceWeapons.find(source);
                if (found == models.m_SourceWeapons.end() || found->second.fire != 1)
                    return base;
                const auto& w = found->second;
                auto info = profile.data();
                memcpy(info, base, profile.size());
                memcpy(info + WeaponTargetRange, &w.range, sizeof(float));
                memcpy(info + WeaponRange, &w.range, sizeof(float));
                const auto clip = uint16_t(w.clip);
                memcpy(info + WeaponClipDamage, &clip, sizeof(clip));
                // SA applies damage separately for each shotgun pellet.
                if (w.slot != 4)
                {
                    const auto damage = uint16_t(w.damage);
                    memcpy(info + WeaponClipDamage + sizeof(clip), &damage, sizeof(damage));
                }
                if constexpr (Site == 0x73B5A4)
                {
                    static const bool trace = CFileMgr::HasArgument(" -stories-probe");
                    if (trace)
                        game->m_Output << "WEAPON impact actor=" << actor << " source=" << source
                                       << " model=" << *reinterpret_cast<const int*>(ped + PedWeaponModel)
                                       << " range=" << w.range << " clip=" << w.clip << " damage="
                                       << *reinterpret_cast<const uint16_t*>(info + WeaponClipDamage + 2) << "\n";
                }
                return info;
            }
            static void Install()
            {
                original = reinterpret_cast<decltype(original)>(OriginalCall(Site, addr::GetWeaponInfo));
                Branch(Site, uintptr_t(&Lookup), 0xE8);
            }
        };

        template<uintptr_t Site, uintptr_t InfoSite = 0> struct tSkill
        {
            static inline u8(__thiscall* original)(void*, int);
            static u8 __fastcall Level(void* ped, void*, int weapon)
            {
                // Use the standard animation and weapon table, independent
                // of CJ's experience. Preserve NPC and police weapon settings.
                const bool player = CPlayerRules::Active() && ped && ped == *reinterpret_cast<void**>(addr::PlayerPed);
                const u8 skill = player ? 1 : original(ped, weapon);
                if constexpr (InfoSite)
                    tWeaponLookup<InfoSite>::owner = static_cast<u8*>(ped);
                return skill;
            }
            static void Install()
            {
                original = reinterpret_cast<decltype(original)>(OriginalCall(Site, 0x5E3B60));
                Branch(Site, uintptr_t(&Level), 0xE8);
                if constexpr (InfoSite)
                    tWeaponLookup<InfoSite>::Install();
            }
        };

        // These sites use the parameterless CPed::GetWeaponSkill overload.
        template<uintptr_t Site, uintptr_t InfoSite> struct tActiveSkill
        {
            static inline u8 (__thiscall* original)(u8*);
            static u8 __fastcall Level(u8* ped, void*)
            {
                const auto skill = original(ped);
                tWeaponLookup<InfoSite>::owner = ped;
                return skill;
            }
            static void Install()
            {
                original = reinterpret_cast<decltype(original)>(OriginalCall(Site, 0x5E6580));
                Branch(Site, uintptr_t(&Level), 0xE8);
                tWeaponLookup<InfoSite>::Install();
            }
        };
    }

    void CPlayerRules::Install()
    {
        using namespace host;
        tRestartPenalty<0x442E4E>::Install(); // Wasted
        tRestartPenalty<0x443207>::Install(); // Busted
        processThread = reinterpret_cast<Script>(OriginalCall(ScriptCall, 0x469F00));
        processHunger = reinterpret_cast<Hunger>(OriginalCall(HungerCall, 0x56E610));
        showStats = reinterpret_cast<VitalStats>(OriginalCall(VitalCall, 0x5408B0));
        Branch(ScriptCall, uintptr_t(&ProcessThread), 0xE8);
        Branch(HungerCall, uintptr_t(&HungerTick), 0xE8);
        Branch(VitalCall, uintptr_t(&VitalPanel), 0xE8);
        tForbiddenTerritories<0x442AE5>::Install(); // CGameLogic::Update
        tForbiddenTerritories<0x562E3A>::Install(); // CWanted::Update

        // CPed::GetWeaponSkill(active) delegates through SkillCall. The
        // weapon-specific overload also has direct callers in combat and AI.
        []<uintptr_t... Sites>(std::index_sequence<Sites...>) { (tSkill<Sites>::Install(), ...); }(
            std::index_sequence<SkillCall, 0x55B4E4, 0x5E8899, 0x5E88F3, 0x609780, 0x60979C, 0x609F8B>{});
        tSkill<0x60C130, 0x60C137>::Install(); // Player targeting
        tSkill<0x73AEC5, 0x73AED5>::Install(); // Reload
        tSkill<0x73B4D6, 0x73B4E4>::Install(); // Initialise
        tSkill<0x73DB55, 0x73DB65>::Install(); // Update
        tSkill<0x73FB50, 0x73FB60>::Install(); // FireInstantHit
        tSkill<0x74235A, 0x742363>::Install(); // Fire
        tActiveSkill<0x73B59B, 0x73B5A4>::Install(); // DoBulletImpact
        tActiveSkill<0x60B4CC, 0x60B4D3>::Install(); // MakeChangesForNewWeapon refills the clip
        tActiveSkill<0x5893D3, 0x5893DA>::Install(); // HUD ammo
        tActiveSkill<0x62D3CC, 0x62D3D3>::Install(); // Gang drive-by
        tActiveSkill<0x62D446, 0x62D44D>::Install();
        // Only the local player's vehicle calls FireFromCar in this build.
        tWeaponLookup<0x74217D, true>::Install(); // Drive-by clip refill
        tWeaponLookup<0x73EC50, true>::Install(); // FireInstantHitFromCar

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
