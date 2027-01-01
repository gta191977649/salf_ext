#include "Platform/SA/PedDamage.h"
#include "Platform/SA/Host.h"
#include "Core/Game.h"

namespace stories::host
{
    namespace
    {
        // SA 1.0 US CEventDamage::AffectsPed. Its source type check is at
        // 0x4B3624. Only the original event may calculate or apply damage.
        constexpr uintptr_t AffectsPed = 0x4B35A0, GetPedRef = 0x54FF60;
        constexpr unsigned SourceEntity = 0x14, PedType = 0x598;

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

        bool __fastcall GunThreat(const u8* event, void*, const u8* target)
        {
            // SA CEventGunAimedAt may replace an active kill objective
            // with a civilian surrender. Keep explicit scripted waits,
            // bystanders and actors threatened by a different ped intact.
            const auto& game = Current();
            if (selected && game && game->m_pWorld && !game->m_bStopped && target)
            {
                const auto& world = *game->m_pWorld;
                const auto reference = reinterpret_cast<int(__cdecl*)(const void*)>(GetPedRef);
                const auto source = *reinterpret_cast<const u8* const*>(event + SourceEntity);
                const auto& states = world.m_Peds.m_State;
                const auto actor = states.find(reference(target));
                if (actor != states.end() && source && !actor->second.waitState)
                {
                    const auto aim = reference(source);
                    if (aim > 0 && (actor->second.attackTarget == aim || actor->second.driveByTarget == aim))
                        return false;
                }
            }
            return OriginalGunThreat(event, nullptr, target);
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
                    reinterpret_cast<int(__cdecl*)(const void*)>(GetPedRef)(target) == player.m_nActor)
                {
                    ++game->m_nTestHitsBlocked;
                    return false;
                }
                const auto source = *reinterpret_cast<const u8* const*>(event + SourceEntity);
                if (source && (source[sa::addr::EntityTypeOffset] & 7) == 3)
                {
                    const auto reference = reinterpret_cast<int(__cdecl*)(const void*)>(GetPedRef);
                    const auto& actors = game->m_pWorld->m_Peds.m_State;
                    const auto victim = actors.find(reference(target));
                    if (victim != actors.end() && victim->second.damageGangs != 0xffff)
                    {
                        const auto attacker = actors.find(reference(source));
                        const int type = attacker != actors.end() && attacker->second.scriptType >= 0
                                             ? attacker->second.scriptType
                                             : *reinterpret_cast<const int*>(source + PedType);
                        if (!victim->second.AllowsGangDamage(type))
                            return false;
                    }
                }
            }
            return OriginalAffectsPed(event, nullptr, target);
        }
    } // namespace

    bool InstallPedDamageFilter()
    {
        static bool installed = false;
        if (!installed)
        {
            if (!Matches(AffectsPed, "\x83\xec\x0c\x56\x8b\xf1"))
                return false;
            if (!Matches(0x4B4EE0, "\x56\x8b\x74\x24\x08"))
                return false;
            Branch(0x4B4EE0, uintptr_t(&GunThreat), 0xE9);
            Branch(AffectsPed, uintptr_t(&AffectsVcsPed), 0xE9);
            installed = true;
        }
        return true;
    }
} // namespace stories::host
