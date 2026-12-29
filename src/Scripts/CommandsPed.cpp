#include "World/World.h"
#include "Game/VCS/ScriptCommands.h"
#include "Animation/AnimMgr.h"
#include "Platform/SA/PedRender.h"
#include "Platform/SA/PedDamage.h"
#include <cstdlib>
#include <numbers>
namespace stories
{
    using enum stories::vcs::eScriptCommands;
    bool CWorld::ProcessPedCommands(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        auto& a = d.args;
        int h = a.empty() ? 0 : a[0].AsInt();
        auto I = [&](int i) { return a.at(i).AsInt(); };
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        auto xyz = [&](int i) { return CVector{F(i), F(i + 1), F(i + 2)}; };
        auto test = [&](bool value) { t.UpdateCompareFlag(value, d.neg); };
        auto savePed = [&](int i)
        {
            int id = m_ScriptEngine.GetResult();
            Require(id > 0, "ped allocation");
            m_Peds.m_Peds.Register(id, t.m_nOwnerId);
            a[i].Set(id);
        };
        switch (d.op)
        {
        case COMMAND_IS_CHAR_PED_TYPE:
        {
            if (!IsPedValid(h))
                return false;
            const auto type = h == m_Player.m_nActor ? 0 : m_Peds.m_State[h].scriptType;
            if (type < 0)
                return false;
            test(type == I(1));
            break;
        }
        case COMMAND_UNKNOWN_CHAR_COMMAND_5618:
        {
            // 0041C260 follows the ped's combat reference, returning only a live pool handle of type PED.
            int target = -1;
            if (IsPedValid(h))
            {
                const auto& state = m_Peds.m_State[h];
                if (IsPedValid(state.preferredTarget) &&
                    (GetPosition(h) - GetPosition(state.preferredTarget)).GetLength() < 20.f)
                    target = state.preferredTarget;
                else if (IsPedValid(state.attackTarget))
                    target = state.attackTarget;
                else if (IsPedValid(state.driveByTarget))
                    target = state.driveByTarget;
            }
            a[1].Set(target);
            break;
        }
        case COMMAND_IS_CHAR_STUCK:
        {
            auto ped = IsPedValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h) : nullptr;
            auto intel = ped ? *reinterpret_cast<u8**>(ped + sa::addr::PedIntelligence) : nullptr;
            if (!intel)
                return false;
            test(*reinterpret_cast<uint16_t*>(intel + sa::addr::IntelligenceStuckState) == 1);
            break;
        }
        case COMMAND_UNKNOWN_CHAR_COMMAND_7359:
        {
            // SLUS 0x41E404 only saves the chosen side on the ped.
            if (!IsPedValid(h))
                return false;
            if (I(2) >= 0 && I(2) <= 2)
            {
                auto& flags = m_Peds.m_State[h].pedFlags[1];
                flags = (flags & ~(3ull << 38)) | (uint64_t(I(2)) << 38);
            }
            break;
        }
        case COMMAND_SET_CHAR_EVASIVE_DIVE:
        {
            if (!IsPedValid(h) || !IsVehicleValid(I(1)))
                return false;
            auto car = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(I(1));
            if (!car)
                return false;
            auto& state = m_Peds.m_State[h];
            state.pedFlags[0] |= 1ull << 18;
            // SLUS 0x209EC4 chooses +/- pi/2 from the vehicle velocity.
            const auto velocity = *reinterpret_cast<const CVector*>(car + sa::addr::MoveSpeedOffset);
            const float heading = std::atan2(-velocity.x, velocity.y);
            const auto side = (state.pedFlags[1] >> 38) & 3;
            const float sign = (side == 1 || (!side && (std::rand() & 1) == 0)) ? 1.f : -1.f;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_DIVE_AND_GET_UP, h, sign * std::cos(heading),
                                          sign * std::sin(heading), 1000);
            break;
        }
        case COMMAND_SET_CHAR_DROWNS_IN_WATER:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_DROWNS_IN_WATER, h, I(1));
            break;
        case COMMAND_IS_CHAR_ON_FIRE:
        {
            const auto ped = IsPedValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h) : nullptr;
            if (!ped)
                return false;
            test(*reinterpret_cast<void**>(ped + sa::addr::PedFire) != nullptr);
            break;
        }
        case COMMAND_HAS_CHAR_BEEN_PHOTOGRAPHED:
            if (!IsPedValid(h))
                return false;
            // SA 0x48BB50 and SLUS 0x4197D8 consume this ped's flag on a positive read.
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_CHAR_BEEN_PHOTOGRAPHED, h));
            break;
        case COMMAND_UNKNOWN_CHAR_CHECK_COMMAND_3553:
        {
            if (!IsPedValid(h))
                return false;
            const auto actor = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            if (!actor)
                return false;
            // SLUS 0x41D0B8 accepts a walk or low-state residual movement.
            // SA inserts the turn states before WALK. Never compare its raw state to PS2's 2.
            const int movement = *reinterpret_cast<const int*>(actor + sa::addr::PedMoveState);
            const int state = *reinterpret_cast<const int*>(actor + sa::addr::PedState);
            const auto speed = *reinterpret_cast<const CVector*>(actor + sa::addr::MoveSpeedOffset);
            constexpr int Walk = 4, Jump = 41, GetUp = 43;
            const bool walking = movement == Walk || (movement < Walk && speed.GetLength() > 0.f);
            test(walking && (state < Jump || state > GetUp) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_ON_FOOT, h));
            break;
        }
        case COMMAND_IS_CHAR_STOPPED:
            if (!IsPedValid(h))
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_STOPPED, h));
            break;
        case COMMAND_DONT_REMOVE_CHAR:
            if (!IsPedValid(h) || h == m_Player.m_nActor)
                return false;
            // Transfer the script's cleanup responsibility to the calling thread.
            // The PS2 handler marks this ped mission-created even in a resident shop.
            if (auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h))
            {
                ped[sa::addr::PedCreatedByOffset] = 2;
                m_Peds.m_Peds.Register(h, t.m_nOwnerId);
            }
            else
                return false;
            break;
        case COMMAND_SET_CHAR_CAN_BE_DAMAGED_BY_MEMBERS_OF_GANG:
        {
            if (!IsPedValid(h) || !host::InstallPedDamageFilter())
                return false;
            // SLUS-21590 0x419DD0 narrows the shift result to eight bits.
            auto& mask = m_Peds.m_State[h].damageGangs;
            const auto gang = u8(1u << (I(1) & 31));
            mask = I(2) ? mask | gang : mask & ~gang;
            break;
        }
        case COMMAND_SET_CHAR_CEASE_ATTACK_TIMER:
        {
            if (!IsPedValid(h))
                return false;
            auto& state = m_Peds.m_State[h];
            state.ceaseAttackDelay = u32(I(1));
            if (!state.ceaseAttackDelay)
                state.attackStarted = 0;
            break;
        }
        case COMMAND_SET_CHAR_IN_PLAYERS_GROUP_CAN_FIGHT:
        case COMMAND_SET_CHAR_CROUCH_WHEN_THREATENED:
        {
            auto ped = IsPedValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h) : nullptr;
            if (!ped)
                return false;
            const bool crouch = d.op == COMMAND_SET_CHAR_CROUCH_WHEN_THREATENED;
            auto& flags = ped[sa::addr::PedCombatFlags];
            const auto mask = crouch ? sa::addr::PedCrouchWhenScared : sa::addr::PedDontFight;
            const bool enabled = crouch ? I(1) != 0 : I(1) == 0;
            flags = u8(enabled ? flags | mask : flags & ~mask);
            break;
        }
        case COMMAND_CHAR_WANDER_DIR:
            if (!IsPedValid(h) || I(1) < -1 || I(1) > 7)
                return false;
            if (I(1) >= 0)
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, h, 45.f * I(1));
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_WANDER_STANDARD, h);
            break;
        case COMMAND_SET_CHAR_MONEY:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_MONEY, h, I(1));
            break;
        case COMMAND_IS_CHAR_MODEL:
        {
            const int model = m_ModelInfo.GetModelId(I(1));
            if (model < 0)
                return false;
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_MODEL, h, model));
            break;
        }
        case COMMAND_SET_CHAR_ANSWERING_MOBILE:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_USE_MOBILE_PHONE, h, int(I(1) != 0));
            break;
        case COMMAND_UNKNOWN_CHAR_CHECK_COMMAND_8517:
            test(IsPedValid(h) && (m_Peds.m_State[h].pedFlags[2] & (1ull << 5)));
            break;
        case COMMAND_UNKNOWN_IS_SPECIFIED_AREA_FOR_CHAR_SET_UP:
            // 0x3BB1D8 reads the bit written by the specified-area setter.
            test(IsPedValid(h) && (m_Peds.m_State[h].pedFlags[1] & (1ull << 62)));
            break;
        case COMMAND_HAS_CHAR_SPOTTED_CHAR:
            test(IsPedValid(h) && IsPedValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_CHAR_SPOTTED_CHAR, h, I(1)));
            break;
        case COMMAND_GET_DEAD_CHAR_PICKUP_COORDS:
        case COMMAND_GET_DEAD_CHAR_COORDINATES:
            if (!IsPedValid(h) || !a[1].ptr || !a[2].ptr || !a[3].ptr)
                return false;
            m_ScriptEngine.ExecuteCommand(d.op == COMMAND_GET_DEAD_CHAR_PICKUP_COORDS
                                              ? sa::COMMAND_GET_DEAD_CHAR_PICKUP_COORDS
                                              : sa::COMMAND_GET_DEAD_CHAR_COORDINATES,
                                          h, sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
            for (unsigned i = 0; i < 3; ++i)
                a[i + 1].Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(i)));
            break;
        case COMMAND_SET_CHAR_PED_STATS_TO:
        {
            // GAME.DTZ STAT_PLAYER..STAT_GANG9 match SA's indices. SA adds
            // STAT_GANG10 before STAT_STREET_GUY..STAT_COWARD.
            if (!IsPedValid(h) || I(1) < 0 || I(1) > 41)
                return false;
            auto ped = reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            if (!ped)
                return false;
            reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::SetPedStats)(ped, I(1) + int(I(1) >= 13));
            break;
        }
        case COMMAND_MAKE_CHARS:
        {
            // The PS2 starts a conversation on both peds, with the same end time.
            if (!IsPedValid(h) || !IsPedValid(I(1)) || h == I(1) || I(2) < 0)
                return false;
            for (int i = 0; i < 2; ++i)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_CHAT_WITH_CHAR, I(i), I(1-i), int(!i), 1);
                m_Peds.m_State[I(i)].chatUntil = m_Scripts.m_VM.m_nClock + I(2);
            }
            break;
        }
        case COMMAND_SET_CHAR_AS_PLAYER_FRIEND:
        {
            if (!IsPedValid(h) || I(1) != m_Player.m_nActor || !IsPedValid(I(1)))
                return false;
            auto& flags = m_Peds.m_State[h].pedFlags[1];
            constexpr uint64_t friendly = 1ull << 28;
            flags = I(2) ? flags | friendly : flags & ~friendly;
            // Player 1 has SA ped type zero. Only change this ped's relationship.
            m_ScriptEngine.ExecuteCommand(I(2) ? sa::COMMAND_SET_CHAR_RELATIONSHIP :
                                                sa::COMMAND_CLEAR_CHAR_RELATIONSHIP, h, 1, 0);
            break;
        }
        case COMMAND_UNKNOWN_CHAR_COMMAND_7845:
        {
            // 001FA430 keeps a registered vehicle reference. Combat objectives
            // choose whether to fire. Do not replace their tasks on every poll.
            if (!IsPedValid(h) || (I(1) != -1 && !IsVehicleValid(I(1))))
                return false;
            auto& target = m_Peds.m_State[h].vehicleTarget;
            if (target != I(1) && I(1) != -1 && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_DRIVE_BY, h, -1, I(1), 0.f, 0.f, 0.f, 100.f, 0, 0, 50);
            target = I(1);
            break;
        }
        case COMMAND_IS_CHAR_SURRENDERING:
        {
            // 0x41CE18 accepts wait states 17 and 18. A cower animation
            // started by state 15 is not itself a surrender.
            if (!IsPedValid(h))
                return false;
            const auto& state = m_Peds.m_State[h];
            const bool surrender = (state.waitState == 17 || state.waitState == 18) &&
                                   state.waitUntil > m_Scripts.m_VM.m_nClock;
            auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            auto intel = ped ? *reinterpret_cast<u8**>(ped + sa::addr::PedIntelligence) : nullptr;
            const auto active = [&](int type)
            {
                using Find = void*(__thiscall*)(void*, int);
                return intel && reinterpret_cast<Find>(sa::addr::FindActiveTaskByType)(
                                    intel + sa::addr::IntelligenceTaskManager, type);
            };
            test(surrender || active(sa::addr::TaskSimpleHandsUp) || active(sa::addr::TaskSimpleCower));
            break;
        }
        case COMMAND_NOP_CHAR_VCS_0504:
            // 0x41E088 reads four values and resolves the first with
            // CPools::GetPed. The return is discarded, even for a stale id.
            if (a.size() != 4)
                return false;
            if (IsPedValid(h))
                (void)reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            break;
        case COMMAND_UNKNOWN_CHAR_AUDIO_COMMAND_5171:
            // US PS2 0x367288 consumes one argument and calls 0x2FADF0.
            // Its audio target at 0x1C20E0 is exactly "jr ra; nop".
            if (a.size() != 1)
                return false;
            break;
        case COMMAND_UNKNOWN_CHAR_AUDIO_COMMAND_8157:
            // 001C20A8 selects a voice bank. 001C8558 dispatches IDs 1..29.
            if (!IsPedValid(h) || I(1) < -1 || I(1) > 29)
                return false;
            m_Peds.m_State[h].speechProfile = I(1);
            break;
        case COMMAND_GET_RANDOM_CHAR_OF_SPECIFIED_MODEL_IN_AREA_3D:
        case COMMAND_GET_RANDOM_CHAR_IN_AREA:
        case COMMAND_GET_RANDOM_CHAR_IN_AREA_NO_CHECKS:
        {
            auto pool = *reinterpret_cast<u8**>(sa::addr::PedPool);
            const bool specified = d.op == COMMAND_GET_RANDOM_CHAR_OF_SPECIFIED_MODEL_IN_AREA_3D;
            if (!pool || !a.back().ptr)
                return false;
            const bool byType = d.op == COMMAND_GET_RANDOM_CHAR_IN_AREA;
            if (byType && (!IsPedValid(m_Player.m_nActor) || a.size() != 8))
                return false;
            const float level = byType ? GetPosition(m_Player.m_nActor).z : 0.f;
            const int first = specified ? m_ModelInfo.GetModelId(I(6)) : -1;
            const int second = specified ? m_ModelInfo.GetModelId(I(7)) : -1;
            if (specified && first < 0 && second < 0)
                return false;
            int found = -1;
            auto flags = *reinterpret_cast<u8**>(pool + 4);
            for (int i = *reinterpret_cast<int*>(pool + 8) - 1; i >= 0; --i)
            {
                if (flags[i] & 0x80)
                    continue;
                const int ped = (i << 8) | flags[i];
                if (ped == m_Player.m_nActor || m_Peds.m_Peds.Contains(ped))
                    continue;
                auto ptr = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(ped);
                if (!ptr || (ptr[sa::addr::PedCreatedByOffset] != 1 && !m_Population.HasPed(ped)) ||
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) ||
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
                    continue;
                if (byType)
                {
                    // SLUS 0x415AE8 scans backwards, excluding the last result
                    // and peds outside the player's five-metre height band.
                    if (ped == m_Peds.m_nLastRandomPed || std::abs(GetPosition(ped).z - level) > 5.f)
                        continue;
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_PED_TYPE, ped, sa::tScriptOutput{0});
                    const int type = m_ScriptEngine.GetResult();
                    // 0x25B668 groups civilians, gangs and criminal/prostitute.
                    // SA has two extra ped types before the last group.
                    if (!(((type == 4 || type == 5) && I(4)) || ((type >= 7 && type <= 15) && I(5)) ||
                          ((type == 20 || type == 22) && I(6))))
                        continue;
                }
                if (specified)
                {
                    // SLUS-21590 0x41C97C accepts either model before testing the box.
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_MODEL, ped, sa::tScriptOutput{0});
                    if (m_ScriptEngine.GetResult() != first && m_ScriptEngine.GetResult() != second)
                        continue;
                    if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_AREA_3D, ped, F(0), F(1), F(2),
                                                       F(3), F(4), F(5), 0))
                        continue;
                }
                else if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_AREA_2D, ped, F(0), F(1), F(2), F(3), 0))
                    continue;
                found = ped;
                if (byType)
                {
                    m_Peds.m_nLastRandomPed = ped;
                    ptr[sa::addr::PedCreatedByOffset] = 2;
                }
                if (m_Population.HasPed(ped))
                    m_Peds.m_State[ped].scriptType = m_Population.TakePed(ped);
                m_Peds.m_Peds.Register(ped, t.m_nOwnerId);
                break;
            }
            a.back().Set(found);
            break;
        }
        case COMMAND_UNKNOWN_COMMAND_7272:
            // US 0041C048 tests the crouching bit set by 0030A150 (0309).
            if (!IsPedValid(h))
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DUCKING, h));
            break;
        case COMMAND_TIE_CHAR:
            if (!IsPedValid(h) || !IsPedValid(I(1)) || h == I(1))
                return false;
            m_Peds.m_State[h].suspendReentry = false;
            m_Peds.m_State[h].leader = I(1);
            m_Peds.m_State[h].nextFollow = 0;
            break;
        case COMMAND_CLEAR_CHAR_LEADERSHIP:
            if (!IsPedValid(h))
                return false;
            for (auto& [member, state] : m_Peds.m_State)
            {
                if (state.leader != h)
                    continue;
                if (IsPedValid(member))
                {
                    if (state.followTask >= 0)
                    {
                        m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, member, state.followTask,
                                                      sa::tScriptOutput{0});
                        if (m_ScriptEngine.GetResult() != 7)
                            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, member);
                    }
                    state.SetBoarding(member, false);
                }
                state.leader = state.followTask = -1;
            }
            break;
        case COMMAND_CLEAR_LEADER:
        {
            if (!IsPedValid(h))
                return false;
            auto& state = m_Peds.m_State[h];
            if (state.followTask >= 0)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, h, state.followTask, sa::tScriptOutput{0});
                if (m_ScriptEngine.GetResult() != 7)
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, h);
            }
            state.SetBoarding(h, false);
            state.leader = state.followTask = -1;
            break;
        }
        case COMMAND_CHAR_IN_RANGE_OF_PLAYER:
            // SLUS 0041648C compares the ped's leader pointer and a detached bit.
            test(IsPedValid(h) && IsPedValid(I(1)) && m_Peds.m_State[h].leader == I(1) &&
                 !(m_Peds.m_State[h].pedFlags[1] & (1ull << 25)));
            break;
        case COMMAND_UNDRESS_CHAR:
        {
            auto outfit = a.at(1).val.str;
            if (!IsPedValid(h) || outfit.empty())
                return false;
            // 004168C0 finishes streaming the named model before returning.
            // Resolve through GAME.DTZ keys and the converted roster, including
            // script-created doubles. Never recreate the SCM actor or its handle.
            const auto model = m_ModelInfo.GetModelId(m_ModelInfo.FindModel(outfit));
            if (model <= 0 || model >= 300)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_MODEL, h, sa::tScriptOutput{0});
            const int previous = m_ScriptEngine.GetResult();
            if (previous != model)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, model);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
                if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model))
                    return false;
                if (h == m_Player.m_nActor)
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PLAYER_MODEL, m_Player.m_nPlayer, model);
                else
                {
                    auto ped = reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetPed)(h);
                    if (!ped)
                        return false;
                    reinterpret_cast<void(__thiscall*)(void*)>(sa::addr::PedDeleteRwObject)(ped);
                    reinterpret_cast<void(__thiscall*)(void*, unsigned)>(sa::addr::PedSetModelIndex)(ped, model);
                }
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, model);
                if (!IsPedValid(h))
                    return false;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_MODEL, h, sa::tScriptOutput{0});
                if (m_ScriptEngine.GetResult() != model)
                    return false;
            }
            m_Peds.m_State[h].outfit = outfit;
            if (h == m_Player.m_nActor)
                m_Player.m_Outfit = outfit;
            m_Scripts.m_Log << "OUTFIT actor=" << h << " name=" << outfit << " model=" << previous << "->" << model << "\n";
            break;
        }
        case COMMAND_SET_CHAR_OBJ_LEAVE_CAR:
            if (!(IsPedValid(h) && IsVehicleValid(I(1))))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_CAR, h, I(1));
            break;
        case COMMAND_UNKNOWN_COLL_COMMAND_6433:
            if (unsigned(h) >= m_Peds.m_Collectives.size())
                return false;
            test(IsPedValid(I(1)) && m_Peds.AddToCollective(h, I(1), t.m_nOwnerId));
            break;
        case COMMAND_UNKNOWN_COLL_COMMAND_6423:
            if (unsigned(h) >= m_Peds.m_Collectives.size())
                return false;
            m_Peds.m_Collectives[h].members.clear();
            break;
        case COMMAND_UNKNOWN_COLL_SET_COMMAND_4627:
        {
            if (unsigned(h) >= m_Peds.m_Collectives.size() || unsigned(I(1)) >= m_Peds.m_Collectives.size())
                return false;
            auto& group = m_Peds.m_Collectives[h];
            group.owner = t.m_nOwnerId;
            group.opponents = I(1);
            group.radius = float(I(2));
            break;
        }
        case COMMAND_UNKNOWN_COLL_SET_COMMAND_5171:
            m_Peds.m_bRefreshCollectives = true;
            break;
        case COMMAND_SET_COLL_OBJ_DESTROY_CAR:
            if (unsigned(h) >= m_Peds.m_Collectives.size() || !IsVehicleValid(I(1)))
                return false;
            for (int actor : m_Peds.m_Collectives[h].members)
                if (actor != m_Player.m_nActor && IsPedValid(actor) &&
                    !m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, actor))
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_DESTROY_CAR, actor, I(1));
            break;
        case COMMAND_UNKNOWN_CHAR_CHECK_COMMAND_7892:
            test(m_Peds.IsGrabbed(*this, h));
            break;
        case COMMAND_UNKNOWN_COMMAND_2951:
            // SLUS 0x41E5C0 sets bit 0 at +0x1E0, tested by 0x12461C on grab entry.
            if (!IsPedValid(h))
                return false;
            m_Peds.m_State[h].canBeGrabbed = I(1) != 0;
            break;
        case COMMAND_IS_CHAR_WANDER_PATH_CLEAR:
        {
            if (!IsPedValid(h))
                return false;
            // SLUS 0x41C6EC samples four ground points with the script's maximum
            // height change. SA CPedGeometryAnalyser returns a reason, not a bool.
            using CheckPath = unsigned(__cdecl*)(const CVector&, const CVector&, float, int);
            constexpr unsigned clear = 4;
            const auto check = reinterpret_cast<CheckPath>(sa::addr::IsWanderPathClear);
            test(check(GetPosition(h), xyz(1), F(4), 4) == clear);
            break;
        }
        case COMMAND_SET_CHAR_OBJ_DESTROY_CAR:
        {
            if (!IsPedValid(h) || !IsVehicleValid(I(1)))
                return false;
            // Preserve pursuit when a script repeats the same objective each tick.
            auto& state = m_Peds.m_State[h];
            if (state.destroyVehicle == I(1))
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, h,
                                              int(sa::COMMAND_TASK_DESTROY_CAR), sa::tScriptOutput{0});
                if (m_ScriptEngine.GetResult() != 7)
                    break;
            }
            state.ClearMovement();
            state.attackTarget = -1;
            state.burstEnd = state.nextAttack = 0;
            state.destroyVehicle = I(1);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_DESTROY_CAR, h, I(1));
            break;
        }
        case COMMAND_UNKNOWN_CHAR_COMMAND_8375:
            // 0041D588 sets the preferred entity at 0x824. The 001F07C0 search
            // picks it first when present in the 20-unit scan, before regular threats.
            if (!IsPedValid(h) || (I(1) != -1 && !IsPedValid(I(1))))
                return false;
            m_Peds.m_State[h].preferredTarget = I(1);
            break;
        case COMMAND_CAN_CHAR_SEE_DEAD_CHAR:
        {
            // 00418F10 searches nearby dead peds by type, not by pool reference.
            if (!IsPedValid(h))
                return false;
            auto get = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed);
            auto observer = get(h);
            bool visible = false;
            for (const auto& [ped, state] : m_Peds.m_State)
            {
                if (state.scriptType != I(1) || ped == h || !IsPedValid(ped))
                    continue;
                auto other = get(ped);
                if (other && *reinterpret_cast<float*>(other + sa::addr::PedHealth) <= 0.f &&
                    reinterpret_cast<bool(__thiscall*)(void*, void*, bool)>(sa::addr::OurPedCanSeeThisEntity)(
                        observer, other, false))
                {
                    visible = true;
                    break;
                }
            }
            test(visible);
            break;
        }
        case COMMAND_SET_CAR_OBJ_FLEE_CAR:
        {
            // The PS2 signature is (ped, vehicle) despite the catalog name.
            if (!IsPedValid(h) || !IsVehicleValid(I(1)))
                return false;
            auto point = GetPosition(I(1), true);
            if (m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, h, I(1)))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_CAR_AND_FLEE, h, I(1), point.x, point.y, point.z);
            else
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_SMART_FLEE_POINT, h, point.x, point.y, point.z, 60.f, -1);
            break;
        }
        case COMMAND_SET_CHAR_OBJ_GOTO_CHAR_ON_FOOT:
        case COMMAND_SET_CHAR_OBJ_WALK_TO_CHAR:
            if (!(IsPedValid(h) && IsPedValid(I(1))))
                return false;
            {
                // A refreshed VCS objective must not replace SA's damage
                // event or restart the same foot pursuit on every WAIT 0.
                const auto actor = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
                if (!actor)
                    return false;
                if (*reinterpret_cast<const float*>(actor + sa::addr::PedHealth) <= 0.f)
                    break;
                auto& state = m_Peds.m_State[h];
                if (state.goToTarget == I(1))
                {
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, h,
                                                  int(sa::COMMAND_TASK_GOTO_CHAR), sa::tScriptOutput{0});
                    if (m_ScriptEngine.GetResult() != 7)
                        break;
                }
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_GOTO_CHAR, h, I(1), -1, 1.f);
                state.goToTarget = I(1);
            }
            break;
        case COMMAND_SET_CHAR_OBJ_AIM_GUN_AT_CHAR:
            if (!(IsPedValid(h) && IsPedValid(I(1))))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_AIM_GUN_AT_CHAR, h, I(1), -1);
            break;
        case COMMAND_IS_CHAR_ON_SCREEN:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_ON_SCREEN, h));
            break;
        case COMMAND_IS_CHAR_SHOOTING:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_SHOOTING, h));
            break;
        case COMMAND_CLEAR_CHAR_LAST_DAMAGE_ENTITY:
            if (!(IsPedValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_LAST_DAMAGE_ENTITY, h);
            break;
        case COMMAND_SET_CHAR_NEVER_TARGETTED:
            if (!(IsPedValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_NEVER_TARGETTED, h, I(1));
            break;
        case COMMAND_MAKE_CHAR_INVISIBLE:
            // SLUS-21590 0x41DD94 resets the clump alpha. CPed restores it at
            // 0x1F4D38. The separate 0200 opcode sets persistent visibility.
            return IsPedValid(h) && host::StartPedFadeIn(h);
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_7528:
        {
            // SLUS 0x2D5E20 changes the six damage protections and the actor's damage flag.
            // SA 0x56E8AB uses these fields too. Leave the global traffic and wanted state alone.
            if (!IsPedValid(h))
                return false;
            auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            auto& physical = *reinterpret_cast<u32*>(ped + sa::addr::PhysicalFlags);
            physical = I(1) ? physical & ~sa::addr::PhysicalDamageProofs : physical | sa::addr::PhysicalDamageProofs;
            if (auto player = *reinterpret_cast<u8**>(ped + sa::addr::PedPlayerData))
            {
                auto& flags = *reinterpret_cast<u32*>(player + sa::addr::PlayerDataFlags);
                flags = I(1) & 1 ? flags | sa::addr::PlayerCanBeDamaged : flags & ~sa::addr::PlayerCanBeDamaged;
            }
            break;
        }
        case COMMAND_SET_CHAR_PROOFS:
        case COMMAND_SET_CAR_PROOFS:
            if (d.op == COMMAND_SET_CHAR_PROOFS ? !IsPedValid(h) : !IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(d.op == COMMAND_SET_CHAR_PROOFS ? sa::COMMAND_SET_CHAR_PROOFS
                                                                          : sa::COMMAND_SET_CAR_PROOFS,
                                          h, I(1), I(2), I(3), I(4), I(5));
            break;
        case COMMAND_SET_CHAR_ONLY_DAMAGED_BY_PLAYER:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_ONLY_DAMAGED_BY_PLAYER, h, I(1));
            break;
        case COMMAND_PEDTYPE_REMOVE_THREAT:
            return m_Peds.SetTypeThreats(h, m_Peds.m_TypeThreats[h] & ~u32(I(1)));
        case COMMAND_PEDTYPE_ADD_THREAT:
        case COMMAND_CLEAR_ALL_THREATS_FOR_PED_TYPE:
            return m_Peds.SetTypeThreats(h, d.op == COMMAND_PEDTYPE_ADD_THREAT ?
                                            m_Peds.m_TypeThreats[h] | u32(I(1)) : 0);
        case COMMAND_SET_ENTER_CAR_RANGE_MULTIPLIER:
        {
            // SLUS-21590 0x3D51F8 truncates the script float to a signed halfword.
            const float value = F(0);
            if (!std::isfinite(value) || value < -32768.f || value >= 32768.f)
                return false;
            m_Peds.m_nEnterCarRange = int16_t(value);
            break;
        }
        case COMMAND_SET_THREAT_REACTION_RANGE_MULTIPLIER:
            m_Peds.m_nThreatRange = std::max(1, int(F(0)));
            break;
        case COMMAND_IS_PLAYER_WEARING:
            test(h == m_Player.m_nActor && !_stricmp(m_Player.m_Outfit.c_str(), a[1].val.str.c_str()));
            break;
        case COMMAND_WANTED_STARS_ARE_FLASHING:
        {
            auto player = *reinterpret_cast<u8**>(sa::addr::PlayerPed);
            auto data = player ? *reinterpret_cast<u8**>(player + sa::addr::PedPlayerData) : nullptr;
            auto wanted = data ? *reinterpret_cast<u32**>(data) : nullptr;
            if (!wanted)
                return false;
            test(wanted[12] > wanted[11]);
            break;
        }
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_3747:
        case COMMAND_UNKNOWN_CHAR_COMMAND_2682:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_87C3:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_3120:
        case COMMAND_UNKNOWN_COMMAND_6817:
        case COMMAND_UNKNOWN_COMMAND_4681:
        case COMMAND_SET_CHAR_HEED_THREATS:
        case COMMAND_UNKNOWN_COMMAND_AC7B:
        case COMMAND_UNKNOWN_CHAR_COMMAND_2FE6:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_7283:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_C728:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_8319:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_6416:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_2782:
        case COMMAND_SET_CHAR_STOP_SHOOT_DONT_SEEK_ENTITY:
        case COMMAND_UNKNOWN_CHAR_AREA_COMMAND_15F2:
        case COMMAND_SET_CHAR_SEARCH_THREAT:
        case COMMAND_CLEAR_CHAR_THREAT_SEARCH:
        case COMMAND_SET_ANIM_GROUP_FOR_CHAR:
        case COMMAND_GET_ANIM_GROUP_FROM_CHAR:
        case COMMAND_SET_CHAR_ANIM_03FB:
        case COMMAND_SET_CHAR_ANIM_0220:
        case COMMAND_UNKNOWN_CHAR_COMMAND_1167:
        case COMMAND_SET_CHAR_FRIGHTENED_IN_JACKED_CAR:
        case COMMAND_UNKNOWN_CHAR_COMMAND_2618:
        case COMMAND_UNKNOWN_CHAR_COMMAND_76F6:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_2463:
        case COMMAND_SET_CHAR_IGNORE_THREATS_BEHIND_OBJECTS:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_2691:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_8248:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_47E1:
        case COMMAND_UNKNOWN_CHAR_COMMAND_4384:
        case COMMAND_UNKNOWN_PLAYER_COMMAND_4832:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_1736:
        case COMMAND_UNKNOWN_CHAR_UNSET_COMMAND_1736:
        case COMMAND_UNKNOWN_CHAR_CLEAR_COMMAND_1736:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_4828:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_9621:
        {
            if (!IsPedValid(h))
                return false;
            auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            if (!ped)
                return false;
            auto& state = m_Peds.m_State[h];
            auto& hate = *reinterpret_cast<u32*>(ped + sa::addr::PedHate);
            auto& group = *reinterpret_cast<int*>(ped + sa::addr::PedAnimGroup);
            auto flag = [](uint64_t& word, int bit, bool value)
            {
                auto mask = uint64_t(1) << bit;
                word = value ? word | mask : word & ~mask;
            };
            switch (d.op)
            {
            // SLUS 0032C2D8 writes bit 6 of the third CPed flag word (0x1D8).
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_3747: flag(state.pedFlags[2], 6, I(1) != 0); break;
            case COMMAND_UNKNOWN_CHAR_COMMAND_2682: flag(state.pedFlags[1], 55, I(1) != 0); break;
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_87C3: flag(state.pedFlags[0], 31, I(1) != 0); break;
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_3120: flag(state.pedFlags[0], 32, I(1) != 0); break;
            // SLUS 0x41E494 toggles bit 40 in the third CPed word.
            case COMMAND_UNKNOWN_COMMAND_6817: flag(state.pedFlags[2], 40, I(1) != 0); break;
            case COMMAND_UNKNOWN_COMMAND_4681: flag(state.pedFlags[2], 41, I(1) != 0); break;
            case COMMAND_SET_CHAR_HEED_THREATS: flag(state.pedFlags[0], 18, I(1) != 0); break;
            case COMMAND_UNKNOWN_COMMAND_AC7B: flag(state.pedFlags[1], 48, I(1) != 0); break;
            case COMMAND_UNKNOWN_CHAR_COMMAND_2FE6: flag(state.pedFlags[1], 49, I(1) != 0); break;
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_7283: flag(state.pedFlags[2], 11, I(1) != 0); break;
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_C728: flag(state.pedFlags[2], 14, I(1) & 1); break;
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_8319:
                // SLUS 0x41E228 takes only bit zero, then updates CPed + 0x1D8.
                flag(state.pedFlags[2], 35, I(1) & 1);
                if (!(I(1) & 1))
                    state.suspendReentry = false;
                state.knockedOff = (ped[sa::addr::PedCombatFlags] & sa::addr::PedKnockedOffBike) != 0;
                break;
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_6416: flag(state.pedFlags[2], 37, I(1) != 0); break;
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_2782: flag(state.pedFlags[2], 36, I(1) != 0); break;
            case COMMAND_SET_CHAR_STOP_SHOOT_DONT_SEEK_ENTITY: flag(state.pedFlags[0], 41, I(1) != 0); break;
            case COMMAND_UNKNOWN_CHAR_AREA_COMMAND_15F2:
                state.minArea = {std::min(F(1), F(3)), std::min(F(2), F(4)), 0.f};
                state.maxArea = {std::max(F(1), F(3)), std::max(F(2), F(4)), 0.f};
                flag(state.pedFlags[2], 4, I(5) != 0);
                flag(state.pedFlags[2], 5, false);
                flag(state.pedFlags[1], 62, F(1) || F(2) || F(3) || F(4));
                break;
            case COMMAND_SET_CHAR_SEARCH_THREAT:
                state.threats |= u32(I(1));
                if (!(state.pedFlags[2] & (1ull << 3)))
                    hate |= u32(I(1));
                break;
            case COMMAND_CLEAR_CHAR_THREAT_SEARCH:
                state.threats = state.boardingThreats = 0;
                hate = 0;
                break;
            case COMMAND_GET_ANIM_GROUP_FROM_CHAR:
            {
                const int scriptGroup = state.streamedMoveGroup >= 0 ? state.streamedMoveGroup :
                    m_CutsceneMgr.m_Animations.ToScriptMoveGroup(group);
                if (scriptGroup < 0)
                    return false;
                a[1].Set(scriptGroup);
                break;
            }
            case COMMAND_SET_ANIM_GROUP_FOR_CHAR:
            {
                const auto& manager = m_CutsceneMgr.m_Animations;
                const int target = manager.ToHostMoveGroup(I(1));
                const bool streamed = target < 0 || !CAnimManager::IsMoveGroupLoaded(target);
                const int hostGroup = streamed ? manager.ToHostMoveGroup(0) : target;
                if (hostGroup < 0 || !CAnimManager::IsMoveGroupLoaded(hostGroup) ||
                    (streamed && !manager.HasMoveClips(I(1))))
                    return false;
                auto clump = *reinterpret_cast<void**>(ped + sa::addr::EntityClump);
                if (state.streamedMoveGroup >= 0 && !streamed)
                    manager.UpdateMoveClips(clump, state.streamedMoveGroup, group, hostGroup);
                state.streamedMoveGroup = streamed ? I(1) : -1;
                group = hostGroup;
                if (streamed)
                    manager.UpdateMoveClips(clump, I(1), group);
                flag(state.pedFlags[1], 52, false);
                break;
            }
            case COMMAND_SET_CHAR_ANIM_03FB:
            case COMMAND_SET_CHAR_ANIM_0220:
            {
                // SLUS-21590 0x20ED50 dispatches wait states through the table
                // at 0x4ABD70. Several handlers share an animation and timer.
                auto waitClip = [](int code)
                {
                    switch (code)
                    {
                    case 13: return 11;  // SLUS 0x20F0D0
                    case 14: return 153; // duck_down
                    case 15:
                    case 18: return 157; // handscower
                    case 16: return 15;  // idle_taxi
                    case 17: return 156; // handsup
                    case 19: return 14;  // idle_chat
                    case 24: return 164; // seat_idle (SLUS 20F2A4)
                    case 28: return 219; // bather
                    default: return -1;
                    }
                };
                const int code = I(1);
                int duration = I(2);
                if (code == 13)
                    duration = 5000; // 0x20F0D8 ignores the optional duration for this state.
                else if (duration < 0 && code != 28)
                    duration = code == 24 ? 25000 + std::rand() % 5000 : 3000;
                if (code)
                {
                    const int id = waitClip(code);
                    const auto* clip = m_CutsceneMgr.m_Animations.Find(code == 28 ? 25 : 0, id);
                    if (!clip)
                        return false;
                    if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_ANIMATION_LOADED, "vcposes"))
                    {
                        m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_ANIMATION, "vcposes");
                        m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
                        if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_ANIMATION_LOADED, "vcposes"))
                            return false;
                    }
                    const auto& name = clip->clip;
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_PLAY_ANIM_NON_INTERRUPTABLE, h, name.c_str(),
                                                  "vcposes", code == 24 ? 128.f : 4.f, int(code == 28 || (clip->flags & 2)),
                                                  0, 0, 0, duration);
                }
                else if (const int previous = waitClip(state.waitState); previous >= 0)
                {
                    const auto* clip = m_CutsceneMgr.m_Animations.Find(state.waitState == 28 ? 25 : 0, previous);
                    if (clip && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_PLAYING_ANIM, h, clip->clip.c_str()))
                        m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, h);
                }
                state.waitState = code;
                state.waitDuration = duration;
                state.waitUntil = code && duration > 0 ? m_Scripts.m_VM.m_nClock + duration : 0;
                break;
            }
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_1736:
                state.gangMask |= uint16_t(1u << (I(1) & 31));
                break;
            case COMMAND_UNKNOWN_CHAR_UNSET_COMMAND_1736:
                state.gangMask &= ~uint16_t(1u << (I(1) & 31));
                break;
            case COMMAND_UNKNOWN_CHAR_CLEAR_COMMAND_1736:
                state.gangMask = 0;
                break;
            case COMMAND_UNKNOWN_CHAR_COMMAND_1167: flag(state.pedFlags[1], 53, !I(1)); break;
            case COMMAND_SET_CHAR_FRIGHTENED_IN_JACKED_CAR:
                // SLUS-21590 0041B880 toggles two bits at CPed + 0x1D0.
                // SA 0593 is unhandled. Drag and stay are separate commands.
                flag(state.pedFlags[1], 26, I(1) != 0);
                flag(state.pedFlags[1], 54, I(1) != 0);
                break;
            case COMMAND_SET_CHAR_IGNORE_THREATS_BEHIND_OBJECTS: flag(state.pedFlags[1], 39, I(1)); break;
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_2691: flag(state.pedFlags[2], 3, I(1) & 1); break;
            // SLUS 0x417EA0 controls CPed's forward ground test during Seek.
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_8248: flag(state.pedFlags[0], 33, I(1)); break;
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_47E1:
                // SLUS-21590 0x41DA70 changes the same CEntity collision bit
                // as SET_OBJECT_COLLISION at 0x30F9F8. SA uses a different bit.
                flag(state.entityFlags, 9, I(1));
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COLLISION, h, int(I(1) != 0));
                break;
            case COMMAND_UNKNOWN_PLAYER_COMMAND_4832:
                if (h != m_Player.m_nActor)
                    return false;
                flag(state.playerFlags, 53, I(1));
                break;
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_4828: flag(state.combatFlags, 33, I(1)); break;
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_9621: flag(state.pedFlags[2], 29, I(1)); break;
            case COMMAND_UNKNOWN_CHAR_COMMAND_4384:
                flag(state.pedFlags[0], 30, I(1));
                flag(state.pedFlags[0], 32, I(2));
                flag(state.pedFlags[0], 31, I(3));
                break;
            case COMMAND_UNKNOWN_CHAR_SET_COMMAND_2463: state.combatMode = I(1); break;
            case COMMAND_UNKNOWN_CHAR_COMMAND_2618: state.attackInterval = I(1); break;
            case COMMAND_UNKNOWN_CHAR_COMMAND_76F6: state.burstDuration = I(1); break;
            }
            break;
        }
        case COMMAND_GET_CHAR_IN_CAR_PASSENGER_SEAT:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_IN_CAR_PASSENGER_SEAT, h, I(1), sa::tScriptOutput{0});
            a[2].Set(m_ScriptEngine.GetResult());
            break;
        case COMMAND_MARK_CHAR_AS_NO_LONGER_NEEDED:
        case COMMAND_REMOVE_CHAR_ELEGANTLY:
            if (h == m_Player.m_nActor)
                return false;
            if (IsPedValid(h))
                m_ScriptEngine.ExecuteCommand(d.op == COMMAND_REMOVE_CHAR_ELEGANTLY ?
                    sa::COMMAND_REMOVE_CHAR_ELEGANTLY : sa::COMMAND_MARK_CHAR_AS_NO_LONGER_NEEDED, h);
            // Releasing mission ownership does not invalidate a pool reference.
            // The original script can issue a final task before SA streams the ped out.
            if (d.op == COMMAND_MARK_CHAR_AS_NO_LONGER_NEEDED && m_Peds.m_Peds.Contains(h))
                m_Peds.m_Peds.Register(h, 0);
            else
            {
                m_Peds.m_Attached.erase(h);
                m_Peds.m_State.erase(h);
                m_Peds.m_Running.erase(h);
                m_Peds.m_Peds.Remove(h);
            }
            break;
        case COMMAND_POINT_CAMERA_AT_CHAR:
        case COMMAND_SET_CHAR_CANT_BE_DRAGGED_OUT:
        case COMMAND_SET_CHAR_USE_PEDNODE_SEEK:
        case COMMAND_SET_CHAR_OBJ_RUN_TO_COORD:
        case COMMAND_SET_CHAR_OBJ_SPRINT_TO_COORD:
        case COMMAND_SET_CHAR_OBJ_FLEE_ON_FOOT_TILL_SAFE:
        case COMMAND_SET_CHAR_OBJ_FLEE_CHAR_ON_FOOT_ALWAYS:
        case COMMAND_CHAR_EXIT_CAR:
        case COMMAND_SET_CHAR_OBJ_WAIT_IN_CAR:
        case COMMAND_WARP_CHAR_INTO_CAR:
        case COMMAND_WARP_CHAR_INTO_CAR_AS_PASSENGER:
        {
            if (!IsPedValid(h))
                return false;
            auto& engine = m_ScriptEngine;
            auto& flags = m_Peds.m_State[h].pedFlags[0];
            switch (d.op)
            {
            case COMMAND_POINT_CAMERA_AT_CHAR:
                m_Camera.CancelPan();
                engine.ExecuteCommand(sa::COMMAND_POINT_CAMERA_AT_CHAR, h, I(1), I(2));
                break;
            case COMMAND_SET_CHAR_CANT_BE_DRAGGED_OUT:
                engine.ExecuteCommand(sa::COMMAND_SET_CHAR_CANT_BE_DRAGGED_OUT, h, I(1));
                break;
            case COMMAND_SET_CHAR_USE_PEDNODE_SEEK:
                flags = I(1) ? flags | (1u << 30) : flags & ~uint64_t(1u << 30);
                break;
            case COMMAND_SET_CHAR_OBJ_RUN_TO_COORD:
            case COMMAND_SET_CHAR_OBJ_SPRINT_TO_COORD:
            {
                auto& state = m_Peds.m_State[h];
                state.StartMovement(F(1), F(2));
                const int speed = d.op == COMMAND_SET_CHAR_OBJ_RUN_TO_COORD ? 6 : 7;
                const auto position = GetPosition(h);
                const auto task = state.ShouldUsePathNodes(position) ? sa::COMMAND_TASK_FOLLOW_PATH_NODES_TO_COORD
                                                                     : sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD;
                engine.ExecuteCommand(task, h, F(1), F(2), position.z, speed, -1);
                break;
            }
            case COMMAND_SET_CHAR_OBJ_FLEE_ON_FOOT_TILL_SAFE:
            {
                const auto p = GetPosition(h);
                engine.ExecuteCommand(sa::COMMAND_TASK_SMART_FLEE_POINT, h, p.x, p.y, p.z, 60.f, -1);
                break;
            }
            case COMMAND_SET_CHAR_OBJ_FLEE_CHAR_ON_FOOT_ALWAYS:
                if (!IsPedValid(I(1)))
                    return false;
                engine.ExecuteCommand(sa::COMMAND_TASK_SMART_FLEE_CHAR, h, I(1), 9999.f, -1);
                break;
            case COMMAND_CHAR_EXIT_CAR:
                engine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_ANY_CAR, h);
                break;
            case COMMAND_SET_CHAR_OBJ_WAIT_IN_CAR:
                engine.ExecuteCommand(sa::COMMAND_SET_CHAR_STAY_IN_CAR_WHEN_JACKED, h, 1);
                break;
            case COMMAND_WARP_CHAR_INTO_CAR:
            case COMMAND_WARP_CHAR_INTO_CAR_AS_PASSENGER:
                if (!IsVehicleValid(I(1)))
                    return false;
                if (d.op == COMMAND_WARP_CHAR_INTO_CAR)
                    engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, h, I(1));
                else
                    engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR_AS_PASSENGER, h, I(1), I(2));
                break;
            }
            break;
        }
        case COMMAND_HAS_CHAR_BEEN_DAMAGED_BY_WEAPON:
        {
            // 0x416328 compares the last damage type. 49 and 50 use the
            // melee and weapon classes in 0x258E60, not inventory slots.
            const int kind = I(1) < 0 ? I(1) : CWeapon::DamageType(I(1));
            if (kind < 0 && I(1) >= 0)
                return false;
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_CHAR_BEEN_DAMAGED_BY_WEAPON, h, kind));
            break;
        }
        case COMMAND_UNKNOWN_COMMAND_7441:
            if (!IsPedValid(h))
                return false;
            m_Peds.m_State[h].pathSearchRadius = static_cast<std::int8_t>(I(1));
            break;
        case COMMAND_UNKNOWN_PLAYER_COMMAND_6421:
        {
            if (!IsPedValid(h))
                return false;
            auto& state = m_Peds.m_State[h];
            const unsigned mode = unsigned(I(1)) & 3;
            state.pedFlags[2] = (state.pedFlags[2] & ~(3ull << 12)) | (uint64_t(mode) << 12);
            state.footprintBudget = mode ? unsigned(I(2)) : 0;
            state.footprintTime = m_Scripts.m_VM.m_nClock * 30 / 1000;
            break;
        }
        case COMMAND_SET_CHAR_ACCURACY:
            if (!IsPedValid(h))
                return false;
            // SLUS-21590 0x416178 scales the low byte by 1.25 before
            // truncating and storing the capped percentage on the ped.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_ACCURACY, h, std::min(100, u8(I(1)) * 5 / 4));
            break;
        case COMMAND_SET_CHAR_STAY_IN_SAME_PLACE:
        case COMMAND_SHUT_CHAR_UP:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(d.op == COMMAND_SHUT_CHAR_UP ? sa::COMMAND_SHUT_CHAR_UP :
                                          sa::COMMAND_SET_CHAR_STAY_IN_SAME_PLACE, h, I(1));
            break;
        case COMMAND_IS_CHAR_SITTING_IN_CAR:
            test(IsPedValid(h) && IsVehicleValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_SITTING_IN_CAR, h, I(1)));
            break;
        case COMMAND_SET_CHAR_OBJ_ENTER_CAR_AS_DRIVER:
        case COMMAND_SET_CHAR_OBJ_ENTER_CAR_AS_PASSENGER:
        {
            if (!IsPedValid(h) || !IsVehicleValid(I(1)))
                return false;
            if (!m_Peds.CanReachCar(*this, h, I(1)))
                break;
            // PS2 scripts refresh this objective each frame. Replacing an active task restarts entry.
            const bool driver = d.op == COMMAND_SET_CHAR_OBJ_ENTER_CAR_AS_DRIVER;
            const auto task = driver ? sa::COMMAND_TASK_ENTER_CAR_AS_DRIVER : sa::COMMAND_TASK_ENTER_CAR_AS_PASSENGER;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, h, int(task), sa::tScriptOutput{0});
            if (m_ScriptEngine.GetResult() == 7)
            {
                if (driver)
                    m_ScriptEngine.ExecuteCommand(task, h, I(1), -1);
                else
                    m_ScriptEngine.ExecuteCommand(task, h, I(1), -1, -1);
            }
            break;
        }
        case COMMAND_SET_CHAR_OBJ_KILL_CHAR_ON_FOOT:
        case COMMAND_SET_CHAR_OBJ_KILL_CHAR_ANY_MEANS:
            if (!IsPedValid(h) || !IsPedValid(I(1)))
                return false;
            {
                // VCS refreshes the objective while waiting for a state change.
                // Replacing SA's active task every frame can cancel damage and death events.
                auto& state = m_Peds.m_State[h];
                auto actor = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
                if (!actor)
                    return false;
                if (*reinterpret_cast<const float*>(actor + sa::addr::PedHealth) <= 0.f)
                    break;
                state.ClearMovement();
                if (state.attackTarget == I(1))
                {
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, h,
                                                  int(sa::COMMAND_TASK_KILL_CHAR_ON_FOOT), sa::tScriptOutput{0});
                    if (state.nextAttack || m_ScriptEngine.GetResult() != 7)
                        break;
                }
                state.burstEnd = state.nextAttack = 0;
                state.attackTarget = I(1);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_KILL_CHAR_ON_FOOT, h, I(1));
            }
            break;
        case COMMAND_SET_CHAR_MAX_HEALTH:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_MAX_HEALTH, h, I(1));
            break;
        case COMMAND_SET_CHAR_SUFFERS_CRITICAL_HITS:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_SUFFERS_CRITICAL_HITS, h, I(1));
            break;
        case COMMAND_SET_CHAR_CAN_BE_SHOT_IN_VEHICLE:
            if (!IsPedValid(h))
                return false;
            m_Peds.m_State[h].canBeShotInVehicle = I(1) != 0;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_CAN_BE_SHOT_IN_VEHICLE, h, I(1));
            break;
        case COMMAND_SET_CHAR_STAY_IN_CAR_WHEN_JACKED:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_STAY_IN_CAR_WHEN_JACKED, h, I(1));
            break;
        case COMMAND_SET_CHAR_CROUCH:
            if (!IsPedValid(h) || I(2) < -1)
                return false;
            m_Peds.m_State[h].duckUntil = I(1) && I(2) >= 0 ? m_Scripts.m_VM.m_nClock + I(2) : 0;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_TOGGLE_DUCK, h, I(1));
            break;
        case COMMAND_UNKNOWN_CHAR_COORD_CHECK_COMMAND_6382:
        {
            // Two edges of the footprint relative to its origin, then vertical extent.
            if (!IsPedValid(h))
                return false;
            test(GetPosition(h).IsWithinAngledArea(xyz(1), {F(4), F(5)}, {F(6), F(7)}, F(8)));
            break;
        }

        case COMMAND_SET_CHAR_OBJ_GUARD_AREA:
        {
            if (!IsPedValid(h))
                return false;
            // SLUS 0x10BA10 converts the opposite corners to a circular
            // objective centred on the rectangle, using the larger half-extent.
            auto& state = m_Peds.m_State[h];
            const CVector centre{(F(1) + F(3)) * .5f, (F(2) + F(4)) * .5f, GetPosition(h).z};
            const float radius = .5f * std::max(std::abs(F(3) - F(1)), std::abs(F(4) - F(2)));
            if (state.guardRadius == radius && state.destination.x == centre.x && state.destination.y == centre.y)
                break;
            state.ClearMovement();
            state.attackTarget = state.goToTarget = -1;
            state.burstEnd = state.nextAttack = 0;
            state.destination = centre;
            state.guardRadius = radius;
            state.guardPending = true;
            break;
        }
        case COMMAND_SET_CHAR_OBJ_WAIT_ON_FOOT:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_STAND_STILL, h, -1);
            break;
        case COMMAND_SET_CHAR_RUNNING:
            if (!IsPedValid(h))
                return false;
            if (I(1))
                m_Peds.m_Running.insert(h);
            else
                m_Peds.m_Running.erase(h);
            break;
        case COMMAND_CLEAR_CHAR_WAIT_STATE:
            if (!IsPedValid(h))
                return false;
            m_Peds.m_State[h].waitState = 0;
            m_Peds.m_State[h].waitDuration = -1;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, h);
            break;
        case COMMAND_STOP_CHAR_LOOKING:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_LOOK_AT, h);
            break;
        case COMMAND_CREATE_RANDOM_CHAR:
        case COMMAND_CREATE_RANDOM_CHAR_AS_DRIVER:
        {
            if (d.op == COMMAND_CREATE_RANDOM_CHAR)
            {
                const auto pos = ResolveScriptGround(xyz(0));
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_RANDOM_CHAR, pos.x, pos.y, pos.z, sa::tScriptOutput{0});
            }
            else
            {
                if (!IsVehicleValid(h))
                    return false;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_RANDOM_CHAR_AS_DRIVER, h, sa::tScriptOutput{0});
            }
            const int ped = m_ScriptEngine.GetResult();
            if (ped <= 0 || !m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, ped))
                return false;
            m_Peds.m_Peds.Register(ped, t.m_nOwnerId);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_PED_TYPE, ped, sa::tScriptOutput{0});
            m_Peds.m_State[ped].scriptType = m_ScriptEngine.GetResult();
            a.back().Set(ped);
            break;
        }
        case COMMAND_CREATE_CHAR:
        {
            int m = m_ModelInfo.GetModelId(I(1));
            Require(m >= 0 && m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, m),
                    "missing VCS ped " + std::to_string(I(1)));
            // Resolve the script's ground sentinel before deciding whether this
            // is an explicit underground placement. SA already places the feet.
            const auto at = ResolveScriptGround(xyz(2));
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_CHAR, m_Zones.PedType(h, I(1)), m, at.x, at.y,
                                          at.z, sa::tScriptOutput{0});
            savePed(5);
            m_Peds.m_State[a[5].ptr->AsInt()].scriptType = h;
            if (int area = GetActiveArea(at))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_AREA_VISIBLE, a[5].ptr->AsInt(), area);
            if (HasExplicitHeight(at))
                PlaceDeep(NativeEntity::Ped, a[5].ptr->AsInt(), at);
            break;
        }
        case COMMAND_DELETE_CHAR:
            m_Peds.RemoveFromCollectives(h);
            m_Peds.m_State.erase(h);
            m_Peds.m_Attached.erase(h);
            m_Peds.m_Running.erase(h);
            if (m_Peds.m_Peds.Remove(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_CHAR, h);
            break;
        case COMMAND_UNKNOWN_COMMAND_1693:
            return a.size() == 4 && IsPedValid(h) &&
                   m_Peds.ControlHeliGun(*this, h, I(1) != 0, I(2), I(3) != 0);
        case COMMAND_UNKNOWN_ATTACHED_PLAYER_SET_ANGLE_COMMAND_B516:
        case COMMAND_UNKNOWN_ATTACHED_PLAYER_SET_ANGLE_COMMAND_1969:
        {
            // SLUS-21590 0x41DB20 and 0x41DBB8 only write the attached player's limits.
            if (!IsPedValid(h))
                return false;
            if (h == m_Player.m_nActor && m_Peds.m_Attached.contains(h))
            {
                auto& limit = d.op == COMMAND_UNKNOWN_ATTACHED_PLAYER_SET_ANGLE_COMMAND_B516
                                  ? m_Player.m_fAttachedPitchUp
                                  : m_Player.m_fAttachedPitchDown;
                limit = F(1) * (std::numbers::pi_v<float> / 180.f);
            }
            break;
        }
        case COMMAND_ATTACH_PED_TO_CAR:
        case COMMAND_ATTACH_CHAR_TO_OBJECT:
        {
            const bool object = d.op == COMMAND_ATTACH_CHAR_TO_OBJECT;
            if (!IsPedValid(h) || !(object ? IsObjectValid(I(1)) : IsVehicleValid(I(1))))
                return false;
            int w = CWeapon::Resolve(m_ScriptEngine, I(7));
            if (w < 0)
                return false;
            if (m_Peds.m_Attached.contains(h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DETACH_CHAR_FROM_CAR, h);
            m_ScriptEngine.ExecuteCommand(object ? sa::COMMAND_ATTACH_CHAR_TO_OBJECT : sa::COMMAND_ATTACH_CHAR_TO_CAR,
                                          h, I(1), F(2), F(3), F(4), I(5), F(6), w);
            m_Peds.m_Attached.insert(h);
            if (h == m_Player.m_nActor)
            {
                m_Player.m_fAttachedPitchUp = m_Player.m_fAttachedPitchDown = 0.f;
                m_Player.m_nAttachedWeaponMode = *reinterpret_cast<const uint16_t*>(sa::addr::PlayerWeaponMode);
            }
            m_Scripts.m_Log << "ATTACH " << h << (object ? " object=" : " vehicle=") << I(1) << " offset=" << F(2) << "," << F(3) << ","
                            << F(4) << " weapon=" << w << "\n"
                            << std::flush;
            break;
        }
        case COMMAND_DETACH_CHAR_FROM_CAR:
            if (IsPedValid(h) && m_Peds.m_Attached.erase(h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DETACH_CHAR_FROM_CAR, h);
            break;
        case COMMAND_CHAR_SET_IDLE:
        case COMMAND_SET_CHAR_OBJ_NO_OBJ:
        case COMMAND_STOP_CHAR:
            if (IsPedValid(h))
            {
                auto& state = m_Peds.m_State[h];
                state.ClearMovement();
                state.attackTarget = -1;
                state.burstEnd = state.nextAttack = 0;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, h);
            }
            else
                return false;
            break;
        case COMMAND_TURN_CHAR_TO_FACE_COORD:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, h, (xyz(1) - GetPosition(h)).Heading());
            break;
        case COMMAND_CHAR_LOOK_AT_CHAR_ALWAYS:
            if (!IsPedValid(h) || !IsPedValid(I(1)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_LOOK_AT_CHAR, h, I(1), -1);
            break;
        case COMMAND_TURN_CHAR_TO_FACE_CHAR:
            if (!IsPedValid(h) || !IsPedValid(I(1)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, h,
                                          (GetPosition(I(1)) - GetPosition(h)).Heading());
            break;
        case COMMAND_IS_CHAR_OBJECTIVE_PASSED:
            // 0x10B798 reads the completion bit without consuming it.
            test(IsPedValid(h) && (m_Peds.m_State[h].pedFlags[0] & (1ull << 40)));
            break;
        case COMMAND_CHAR_WALK_TO:
        {
            if (!IsPedValid(h))
                return false;
            auto& state = m_Peds.m_State[h];
            state.StartMovement(F(1), F(2));
            const auto position = GetPosition(h);
            const auto task = state.ShouldUsePathNodes(position) ? sa::COMMAND_TASK_FOLLOW_PATH_NODES_TO_COORD
                                                                 : sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD;
            m_ScriptEngine.ExecuteCommand(task, h, F(1), F(2), position.z, m_Peds.m_Running.contains(h) ? 6 : 4, -1);
            break;
        }

        default:
            return false;
        }
        return true;
    }
} // namespace stories
