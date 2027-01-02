#include "Platform/SA/PedDamage.h"
#include "Platform/SA/Host.h"
#include "Core/Game.h"

namespace stories::host
{
    namespace
    {
        // SA 1.0 US CEventDamage::AffectsPed. Its source type check is at
        // 0x4B3624. Only the original event may calculate or apply damage.
        constexpr uintptr_t AffectsPed = 0x4B35A0;
        constexpr unsigned SourceEntity = 0x14;

        __attribute__((naked)) bool __fastcall OriginalAffectsPed(const void*, void*, const void*)
        {
            // Replay the complete prologue, retaining ECX and the lone stack argument.
            __asm__("subl $12, %esp\n"
                    "pushl %esi\n"
                    "movl %ecx, %esi\n"
                    "movl $0x4B35A6, %eax\n"
                    "jmp *%eax");
        }

        __attribute__((naked)) bool __fastcall OriginalGunThreat(const void*, void*, const void*)
        {
            __asm__("pushl %esi\n"
                    "movl 8(%esp), %esi\n"
                    "movl $0x4B4EE5, %eax\n"
                    "jmp *%eax");
        }

        bool HasCombatObjective(const CWorld& world, const u8* target, const u8* source)
        {
            using namespace sa::addr;
            const auto reference = reinterpret_cast<int(__cdecl*)(const void*)>(GetPedReference);
            const auto& states = world.m_Peds.m_State;
            if (const auto actor = states.find(reference(target)); actor != states.end())
            {
                // Other wait states (e.g. facing a gang) can coexist with an attack.
                const int wait = actor->second.waitState;
                if (wait == 15 || wait == 17 || wait == 18 || (world.IsLcs() && wait == 35))
                    return false;
            }

            // CPed::ReactToPointGun keeps an existing kill objective or gun aim, even
            // when a third party points the gun. Ambient combat has no SCM state.
            auto intel = *reinterpret_cast<u8* const*>(target + PedIntelligence);
            const auto find = reinterpret_cast<void*(__thiscall*)(void*, int)>(FindActiveTaskByType);
            // Check the queue too: an objective can be issued this frame, and an old
            // target handle can outlive a cancelled task. Never latch combat on a ped.
            const auto queued = reinterpret_cast<bool(__thiscall*)(void*, int)>(HasScriptCommandOfTaskType);
            for (int task : {TaskKillPedOnFoot, TaskGunControl, TaskGangDriveBy, TaskDestroyCar})
                if (find(intel + IntelligenceTaskManager, task) || queued(intel + IntelligenceEventGroup, task))
                    return true;
            if (reinterpret_cast<void*(__thiscall*)(void*)>(GetTaskUseGun)(intel))
                return true;

            // Respect scripted fear and non-combatants. Only use current hostility,
            // not gang membership or the fact that the ped carries a weapon.
            if (target[PedCombatFlags] & (PedCrouchWhenScared | PedDontFight))
                return false;
            const auto type = *reinterpret_cast<const unsigned*>(source + PedTypeOffset);
            return type < 32 && (*reinterpret_cast<const u32*>(target + PedHate) & (1u << type));
        }

        bool __fastcall GunThreat(const u8* event, void*, const u8* target)
        {
            // Keep SA's sight, group, vehicle and life checks and its crime report for cops.
            if (!OriginalGunThreat(event, nullptr, target))
                return false;
            const auto& game = Current();
            if ((!selected && !lcsSelected) || !game || game->m_bStopped || !game->m_pWorld)
                return true;
            const auto source = *reinterpret_cast<const u8* const*>(event + SourceEntity);
            return !source || !HasCombatObjective(*game->m_pWorld, target, source);
        }

        bool __fastcall AffectsVcsPed(const u8* event, void*, const u8* target)
        {
            const auto& game = Current();
            if (selected && game && !game->m_bStopped && game->m_pWorld && target)
            {
                // Campaign testing only. Never change the ped's damage flags
                // or interfere with scripted health changes and vehicle damage.
                const auto& player = game->m_pWorld->m_Player;
                if (game->m_bTestGod && player.m_bSpawned &&
                    (game->m_bTestMission || (game->m_PadTest.enabled && game->m_PadTest.approach &&
                                              !game->m_PadTest.failure && game->m_PadTest.owner)) &&
                    reinterpret_cast<int(__cdecl*)(const void*)>(sa::addr::GetPedReference)(target) == player.m_nActor)
                {
                    ++game->m_nTestHitsBlocked;
                    return false;
                }
                const auto source = *reinterpret_cast<const u8* const*>(event + SourceEntity);
                if (source && (source[sa::addr::EntityTypeOffset] & 7) == 3)
                {
                    const auto reference = reinterpret_cast<int(__cdecl*)(const void*)>(sa::addr::GetPedReference);
                    const auto& actors = game->m_pWorld->m_Peds.m_State;
                    const auto victim = actors.find(reference(target));
                    if (victim != actors.end() && victim->second.damageGangs != 0xffff)
                    {
                        const auto attacker = actors.find(reference(source));
                        const int type = attacker != actors.end() && attacker->second.scriptType >= 0
                                             ? attacker->second.scriptType
                                             : *reinterpret_cast<const int*>(source + sa::addr::PedTypeOffset);
                        if (!victim->second.AllowsGangDamage(type))
                            return false;
                    }
                }
            }
            return OriginalAffectsPed(event, nullptr, target);
        }
    } // namespace

    bool InstallGunThreatFilter()
    {
        static bool installed = false;
        if (!installed)
        {
            if (!Matches(sa::addr::GunAimedAtAffectsPed, "\x56\x8b\x74\x24\x08"))
                return false;
            Branch(sa::addr::GunAimedAtAffectsPed, uintptr_t(&GunThreat), 0xE9);
            installed = true;
        }
        return true;
    }

    bool InstallPedDamageFilter()
    {
        static bool installed = false;
        if (!installed)
        {
            if (!Matches(AffectsPed, "\x83\xec\x0c\x56\x8b\xf1"))
                return false;
            Branch(AffectsPed, uintptr_t(&AffectsVcsPed), 0xE9);
            installed = true;
        }
        return true;
    }
} // namespace stories::host
