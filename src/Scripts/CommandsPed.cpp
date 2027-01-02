#include "World/World.h"
#include "Animation/AnimMgr.h"
#include "Animation/AnimBlendAssociation.h"
#include "Core/GameResources.h"
#include "Platform/SA/PedRender.h"
#include "Platform/SA/PedDamage.h"
#include <cstdlib>
#include <numbers>
namespace stories
{
    namespace
    {
        // LCS AssocGroupId to the corresponding SA pedestrian movement styles.
        constexpr std::pair<int, int> LibertyMoveGroups[] = {
            {0, 0}, {31, 54}, {32, 57}, {34, 60}, {35, 63}, {36, 66}, {52, 137},
            {38, 119}, {39, 120}, {40, 121}, {41, 122}, {42, 124}, {43, 123}, {44, 125},
            {45, 129}, {46, 130}, {47, 131}, {48, 132}, {49, 135}, {50, 134}, {51, 136}, {53, 138}};

        int LibertyMoveGroup(int group, bool toHost)
        {
            for (const auto& [script, host] : LibertyMoveGroups)
                if (group == (toHost ? script : host))
                    return toHost ? host : script;
            return -1;
        }
    }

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
        switch (d.operation)
        {
        case scm::eOperation::AddRoutePoint:
        {
            size_t count = 0;
            for (const auto& [id, route] : m_Peds.m_Routes)
                count += route.points.size();
            if (count >= 200)
                return false;
            auto& route = m_Peds.m_Routes[h];
            route.owner = t.m_nOwnerId;
            route.points.push_back(xyz(1));
            break;
        }
        case scm::eOperation::ClearRoute:
            m_Peds.m_Routes.erase(h);
            break;
        case scm::eOperation::SetCharObjFollowRoute:
        {
            const auto route = m_Peds.m_Routes.find(I(1));
            if (!IsPedValid(h) || route == m_Peds.m_Routes.end() || route->second.points.size() < 2 ||
                I(2) < 1 || I(2) > 3)
                return false;
            auto& state = m_Peds.m_State[h];
            if (state.routeId == I(1) && state.routeMode == I(2))
                break;
            state.ClearMovement();
            state.routeId = I(1);
            state.routeMode = I(2);
            state.routePoint = state.routeStep = 1;
            state.attackTarget = state.goToTarget = -1;
            break;
        }
        case scm::eOperation::AddPedsInAreaToColl:
        {
            const auto z = reinterpret_cast<float(__cdecl*)(float, float)>(sa::addr::FindGroundZForCoord)(F(0), F(1));
            a[3].Set(m_Peds.CollectAreaPeds({F(0), F(1), z}, F(2), t.m_nOwnerId));
            break;
        }
        case scm::eOperation::SetCollObjFleeOnFootTillSafe:
        case scm::eOperation::SetCollObjFleeCharOnFootAlways:
        case scm::eOperation::SetCollObjFleeCharOnFootTillSafe:
            if (d.operation != scm::eOperation::SetCollObjFleeOnFootTillSafe && !IsPedValid(I(1)))
                return false;
            for (auto& member : m_Peds.m_AreaMembers)
            {
                if (member.group != h || member.ped < 0)
                    continue;
                if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, member.ped))
                {
                    member = {};
                    continue;
                }
                member.fleePoint = d.operation == scm::eOperation::SetCollObjFleeOnFootTillSafe;
                member.fleeAlways = d.operation == scm::eOperation::SetCollObjFleeCharOnFootAlways;
                member.fleeTarget = member.fleePoint ? -1 : I(1);
                if (m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, member.ped))
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_ANY_CAR, member.ped);
            }
            break;
        case scm::eOperation::ClearColl:
            for (auto& member : m_Peds.m_AreaMembers)
                if (member.group == h)
                    member = {};
            break;
        case scm::eOperation::IsCharPedType:
        {
            if (!IsPedValid(h))
                return false;
            const auto type = h == m_Player.m_nActor ? 0 : m_Peds.m_State[h].scriptType;
            if (type < 0)
                return false;
            test(type == I(1));
            break;
        }
        case scm::eOperation::UnknownCharCommand5618:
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
            // LCS returns a null pool reference when the threat is not a character.
            a[1].Set(IsLcs() && target < 0 ? 0 : target);
            break;
        }
        case scm::eOperation::IsCharStuck:
        {
            auto ped = IsPedValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h) : nullptr;
            auto intel = ped ? *reinterpret_cast<u8**>(ped + sa::addr::PedIntelligence) : nullptr;
            if (!intel)
                return false;
            test(*reinterpret_cast<uint16_t*>(intel + sa::addr::IntelligenceStuckState) == 1);
            break;
        }
        case scm::eOperation::UnknownCharCommand7359:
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
        case scm::eOperation::SetCharEvasiveDive:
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
        case scm::eOperation::RemoveCharWeaponInSlot:
            return IsPedValid(h) && CWeapon::RemoveInSlot(m_ModelInfo, h, I(1));
        case scm::eOperation::SetCharBleeding:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_BLEEDING, h, int(I(1) != 0));
            break;
        case scm::eOperation::SetCharDrownsInWater:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_DROWNS_IN_WATER, h, I(1));
            break;
        case scm::eOperation::IsCharOnFire:
        {
            const auto ped = IsPedValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h) : nullptr;
            if (!ped)
                return false;
            test(*reinterpret_cast<void**>(ped + sa::addr::PedFire) != nullptr);
            break;
        }
        case scm::eOperation::HasCharBeenPhotographed:
            if (!IsPedValid(h))
                return false;
            // Both engines consume the per-ped result. LCS records its own
            // projection and sight test at the instant of the native shutter.
            if (IsLcs())
                test(m_PhotographedPeds.erase(h) != 0);
            else
                test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_CHAR_BEEN_PHOTOGRAPHED, h));
            break;
        case scm::eOperation::UnknownCharCheckCommand3553:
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
        case scm::eOperation::IsCharStopped:
            if (!IsPedValid(h))
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_STOPPED, h));
            break;
        case scm::eOperation::DontRemoveChar:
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
        case scm::eOperation::SetCharCanBeDamagedByMembersOfGang:
        {
            if (!IsPedValid(h) || !host::InstallPedDamageFilter())
                return false;
            // SLUS-21590 0x419DD0 narrows the shift result to eight bits.
            auto& mask = m_Peds.m_State[h].damageGangs;
            const auto gang = u8(1u << (I(1) & 31));
            mask = I(2) ? mask | gang : mask & ~gang;
            break;
        }
        case scm::eOperation::SetCharCeaseAttackTimer:
        {
            if (!IsPedValid(h))
                return false;
            auto& state = m_Peds.m_State[h];
            state.ceaseAttackDelay = u32(I(1));
            if (!state.ceaseAttackDelay)
                state.attackStarted = 0;
            break;
        }
        case scm::eOperation::SetCharInPlayersGroupCanFight:
        case scm::eOperation::SetCharCrouchWhenThreatened:
        {
            auto ped = IsPedValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h) : nullptr;
            if (!ped)
                return false;
            const bool crouch = d.operation == scm::eOperation::SetCharCrouchWhenThreatened;
            auto& flags = ped[sa::addr::PedCombatFlags];
            const auto mask = crouch ? sa::addr::PedCrouchWhenScared : sa::addr::PedDontFight;
            const bool enabled = crouch ? I(1) != 0 : I(1) == 0;
            flags = u8(enabled ? flags | mask : flags & ~mask);
            break;
        }
        case scm::eOperation::CharWanderDir:
            if (!IsPedValid(h) || I(1) < -1 || I(1) > 7)
                return false;
            if (I(1) >= 0)
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, h, 45.f * I(1));
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_WANDER_STANDARD, h);
            break;
        case scm::eOperation::SetCharMoney:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_MONEY, h, I(1));
            break;
        case scm::eOperation::IsCharModel:
        {
            const int model = ResolveScriptModel(I(1));
            if (model < 0)
                return false;
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_MODEL, h, model));
            break;
        }
        case scm::eOperation::SetCharAnsweringMobile:
        {
            if (!IsPedValid(h))
                return false;
            // SA 1.0 CTaskComplexUseMobilePhone creates its own weapon clump
            // during PHONE_IN. AddWeaponModel does not stream its model.
            const bool answer = I(1) != 0;
            if (answer)
            {
                const int visual = m_ModelInfo.m_nMobilePhoneModel;
                if (visual < 0)
                    return false;
                reinterpret_cast<void(__cdecl*)(int, int)>(sa::addr::RequestModel)(visual, 0);
            }
            CStreaming::CModelRequest phone(m_ScriptEngine, sa::addr::ModelCellphone, answer);
            if (answer && !m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, sa::addr::ModelCellphone))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_USE_MOBILE_PHONE, h, int(answer));
            break;
        }
        case scm::eOperation::UnknownCharCheckCommand8517:
            test(IsPedValid(h) && (m_Peds.m_State[h].pedFlags[2] & (1ull << 5)));
            break;
        case scm::eOperation::UnknownIsSpecifiedAreaForCharSetUp:
            // 0x3BB1D8 reads the bit written by the specified-area setter.
            test(IsPedValid(h) && (m_Peds.m_State[h].pedFlags[1] & (1ull << 62)));
            break;
        case scm::eOperation::HasCharSpottedChar:
            test(IsPedValid(h) && IsPedValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_CHAR_SPOTTED_CHAR, h, I(1)));
            break;
        case scm::eOperation::GetDeadCharPickupCoords:
        case scm::eOperation::GetDeadCharCoordinates:
            if (!IsPedValid(h) || !a[1].ptr || !a[2].ptr || !a[3].ptr)
                return false;
            m_ScriptEngine.ExecuteCommand(d.operation == scm::eOperation::GetDeadCharPickupCoords
                                              ? sa::COMMAND_GET_DEAD_CHAR_PICKUP_COORDS
                                              : sa::COMMAND_GET_DEAD_CHAR_COORDINATES,
                                          h, sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
            for (unsigned i = 0; i < 3; ++i)
                a[i + 1].Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(i)));
            break;
        case scm::eOperation::SetCharPedStatsTo:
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
        case scm::eOperation::MakeChars:
        {
            // The PS2 starts a conversation on both peds, with the same end time.
            if (!IsPedValid(h) || !IsPedValid(I(1)) || h == I(1) || I(2) < 0)
                return false;
            for (int i = 0; i < 2; ++i)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_CHAT_WITH_CHAR, I(i), I(1 - i), int(!i), 1);
                m_Peds.m_State[I(i)].chatUntil = m_Scripts.m_VM.m_nClock + I(2);
            }
            break;
        }
        case scm::eOperation::SetCharAsPlayerFriend:
        {
            if (!IsPedValid(h) || !IsScriptPlayer(I(1)) || !IsPedValid(m_Player.m_nActor))
                return false;
            auto& flags = m_Peds.m_State[h].pedFlags[1];
            constexpr uint64_t friendly = 1ull << 28;
            flags = I(2) ? flags | friendly : flags & ~friendly;
            // Player 1 has SA ped type zero. Only change this ped's relationship.
            m_ScriptEngine.ExecuteCommand(
                I(2) ? sa::COMMAND_SET_CHAR_RELATIONSHIP : sa::COMMAND_CLEAR_CHAR_RELATIONSHIP, h, 1, 0);
            break;
        }
        case scm::eOperation::UnknownCharCommand7845:
        {
            // 001FA430 keeps a registered vehicle reference. Combat objectives
            // choose whether to fire. Do not replace their tasks on every poll.
            if (!IsPedValid(h) || (I(1) != -1 && !IsVehicleValid(I(1))))
                return false;
            auto& target = m_Peds.m_State[h].vehicleTarget;
            if (target != I(1) && I(1) != -1 && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_DRIVE_BY, h, -1, I(1), 0.f, 0.f, 0.f, 100.f, 0, 0,
                                              50);
            target = I(1);
            break;
        }
        case scm::eOperation::IsCharSurrendering:
        {
            // 0x41CE18 accepts wait states 17 and 18. A cower animation
            // started by state 15 is not itself a surrender.
            if (!IsPedValid(h))
                return false;
            const auto& state = m_Peds.m_State[h];
            const bool surrender =
                (state.waitState == 17 || state.waitState == 18) && state.waitUntil > m_Scripts.m_VM.m_nClock;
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
        case scm::eOperation::NopCharVcs0504:
            // 0x41E088 reads four values and resolves the first with
            // CPools::GetPed. The return is discarded, even for a stale id.
            if (a.size() != 4)
                return false;
            if (IsPedValid(h))
                (void)reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            break;
        case scm::eOperation::UnknownCharAudioCommand5171:
            // US PS2 0x367288 consumes one argument and calls 0x2FADF0.
            // Its audio target at 0x1C20E0 is exactly "jr ra; nop".
            if (a.size() != 1)
                return false;
            break;
        case scm::eOperation::UnknownCharAudioCommand8157:
            // 001C20A8 selects a voice bank. 001C8558 dispatches IDs 1..29.
            if (!IsPedValid(h) || I(1) < -1 || I(1) > 29)
                return false;
            m_Peds.m_State[h].speechProfile = I(1);
            break;
        case scm::eOperation::IsCharMale:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_MALE, h));
            break;
        case scm::eOperation::SetCharIsChrisCriminal:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_IS_CHRIS_CRIMINAL, h, I(1));
            break;
        case scm::eOperation::GetNumberOfFollowers:
        {
            if (!a[1].ptr || !IsPedValid(h))
                return false;
            int total = 0;
            for (const auto& [ped, state] : m_Peds.m_State)
                if (state.leader == h && IsPedValid(ped))
                    ++total;
            a[1].Set(total);
            break;
        }
        case scm::eOperation::IsCharLeavingVehicleToDie:
        {
            using namespace sa::addr;
            auto* ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(h);
            auto* intel = ped ? *reinterpret_cast<u8**>(ped + PedIntelligence) : nullptr;
            constexpr int leaveCarAndDie = 705;
            test(intel && reinterpret_cast<void*(__thiscall*)(void*, int)>(FindActiveTaskByType)(
                              intel + IntelligenceTaskManager, leaveCarAndDie));
            break;
        }
        case scm::eOperation::GetRandomCharOfSpecifiedModelInArea3d:
        case scm::eOperation::GetRandomCharInZone:
        case scm::eOperation::VcsGetRandomCharInArea:
        case scm::eOperation::VcsGetRandomCharInArea7472:
        case scm::eOperation::GetRandomCharInAreaNoChecks:
        {
            auto pool = *reinterpret_cast<u8**>(sa::addr::PedPool);
            const bool specified = d.operation == scm::eOperation::GetRandomCharOfSpecifiedModelInArea3d;
            if (!pool || !a.back().ptr)
                return false;
            const bool zone = d.operation == scm::eOperation::GetRandomCharInZone;
            const bool byType = zone || d.operation == scm::eOperation::VcsGetRandomCharInArea;
            // 41BD68 keeps the height filter and ownership change of 415AE8,
            // but omits the three category masks and previous-result filter.
            const bool nearby = byType || d.operation == scm::eOperation::VcsGetRandomCharInArea7472;
            if (nearby && (!IsPedValid(m_Player.m_nActor) || a.size() != (byType && !zone ? 8u : 5u)))
                return false;
            const float level = nearby ? GetPosition(m_Player.m_nActor).z : 0.f;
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
                if (!ptr || ptr[sa::addr::PedCreatedByOffset] != 1 ||
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) ||
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
                    continue;
                if (nearby && std::abs(GetPosition(ped).z - level) > 5.f)
                    continue;
                if (byType)
                {
                    // SLUS 0x415AE8 scans backwards, excluding the last result
                    // and peds outside the player's five-metre height band.
                    if (ped == m_Peds.m_nLastRandomPed)
                        continue;
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_PED_TYPE, ped, sa::tScriptOutput{0});
                    const int type = m_ScriptEngine.GetResult();
                    // 0x25B668 groups civilians, gangs and criminal/prostitute.
                    // SA has two extra ped types before the last group.
                    const int mask = zone ? 1 : 4;
                    if (!(((type == 4 || type == 5) && I(mask)) || ((type >= 7 && type <= 15) && I(mask + 1)) ||
                          ((type == 20 || type == 22) && I(mask + 2))))
                        continue;
                }
                if (zone)
                {
                    if (!reinterpret_cast<bool(__thiscall*)(void*)>(sa::addr::IsPedInControl)(ptr) ||
                        !m_Zones.InZone(a[0].val.str, GetPosition(ped)))
                        continue;
                }
                else if (specified)
                {
                    // SLUS-21590 0x41C97C accepts either model before testing the box.
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_MODEL, ped, sa::tScriptOutput{0});
                    if (m_ScriptEngine.GetResult() != first && m_ScriptEngine.GetResult() != second)
                        continue;
                    if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_AREA_3D, ped, F(0), F(1), F(2), F(3),
                                                       F(4), F(5), 0))
                        continue;
                }
                else if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_AREA_2D, ped, F(0), F(1), F(2),
                                                        F(3), 0))
                    continue;
                found = ped;
                if (nearby)
                {
                    m_Peds.m_nLastRandomPed = ped;
                    ptr[sa::addr::PedCreatedByOffset] = 2;
                }
                m_Peds.m_State[ped].scriptType = CPopulation::ScriptType(ped);
                m_Peds.m_Peds.Register(ped, t.m_nOwnerId);
                break;
            }
            a.back().Set(found);
            break;
        }
        case scm::eOperation::UnknownCommand7272:
            // US 0041C048 tests the crouching bit set by 0030A150 (0309).
            if (!IsPedValid(h))
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DUCKING, h));
            break;
        case scm::eOperation::TieChar:
            if (!IsPedValid(h) || !IsPedValid(I(1)) || h == I(1))
                return false;
            m_Peds.m_State[h].suspendReentry = false;
            m_Peds.m_State[h].leader = I(1);
            m_Peds.m_State[h].nextFollow = 0;
            break;
        case scm::eOperation::ClearCharLeadership:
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
        case scm::eOperation::ClearLeader:
        {
            if (!IsPedValid(h))
                return false;
            auto& state = m_Peds.m_State[h];
            if (state.followTask >= 0)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, h, state.followTask,
                                              sa::tScriptOutput{0});
                if (m_ScriptEngine.GetResult() != 7)
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, h);
            }
            state.SetBoarding(h, false);
            state.leader = state.followTask = -1;
            break;
        }
        case scm::eOperation::IsCharInCharsGroup:
            // UpdateFromLeader separates followers beyond 30 world units.
            test(IsPedValid(h) && IsPedValid(I(1)) && m_Peds.m_State[h].leader == I(1) &&
                 !(m_Peds.m_State[h].pedFlags[1] & (1ull << 25)) &&
                 (GetPosition(h) - GetPosition(I(1))).GetLength() <= 30.f);
            break;
        case scm::eOperation::CharInRangeOfPlayer:
            // SLUS 0041648C compares the ped's leader pointer and a detached bit.
            test(IsPedValid(h) && IsScriptPlayer(I(1)) && m_Peds.m_State[h].leader == m_Player.m_nActor &&
                 !(m_Peds.m_State[h].pedFlags[1] & (1ull << 25)));
            break;
        case scm::eOperation::UndressChar:
        {
            auto outfit = a.at(1).val.str;
            if (!IsPedValid(h) || outfit.empty())
                return false;
            // 004168C0 finishes streaming the named model before returning.
            // Resolve through GAME.DTZ keys and the converted roster, including
            // script-created doubles. Never recreate the SCM actor or its handle.
            const auto model = m_ModelInfo.GetModelId(m_ModelInfo.FindModel(outfit));
            if (model <= 0 || (model >= 300 && !m_ModelInfo.IsStoryPed(model)))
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
            m_Scripts.m_Log << "OUTFIT actor=" << h << " name=" << outfit << " model=" << previous << "->" << model
                            << "\n";
            break;
        }
        case scm::eOperation::SetCharObjLeaveCar:
            if (!(IsPedValid(h) && IsVehicleValid(I(1))))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_CAR, h, I(1));
            break;
        case scm::eOperation::UnknownCollCommand6433:
            if (unsigned(h) >= m_Peds.m_Collectives.size())
                return false;
            test(IsPedValid(I(1)) && m_Peds.AddToCollective(h, I(1), t.m_nOwnerId));
            break;
        case scm::eOperation::UnknownCollCommand6423:
            if (unsigned(h) >= m_Peds.m_Collectives.size())
                return false;
            m_Peds.m_Collectives[h].members.clear();
            break;
        case scm::eOperation::UnknownCollSetCommand4627:
        {
            if (unsigned(h) >= m_Peds.m_Collectives.size() || unsigned(I(1)) >= m_Peds.m_Collectives.size())
                return false;
            auto& group = m_Peds.m_Collectives[h];
            group.owner = t.m_nOwnerId;
            group.opponents = I(1);
            group.radius = float(I(2));
            break;
        }
        case scm::eOperation::UnknownCollSetCommand5171:
            m_Peds.m_bRefreshCollectives = true;
            break;
        case scm::eOperation::SetCollObjDestroyCar:
            if (unsigned(h) >= m_Peds.m_Collectives.size() || !IsVehicleValid(I(1)))
                return false;
            for (int actor : m_Peds.m_Collectives[h].members)
                if (actor != m_Player.m_nActor && IsPedValid(actor) &&
                    !m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, actor))
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_DESTROY_CAR, actor, I(1));
            break;
        case scm::eOperation::UnknownCharCheckCommand7892:
            test(m_Peds.IsGrabbed(*this, h));
            break;
        case scm::eOperation::UnknownCommand2951:
            // SLUS 0x41E5C0 sets bit 0 at +0x1E0, tested by 0x12461C on grab entry.
            if (!IsPedValid(h))
                return false;
            m_Peds.m_State[h].canBeGrabbed = I(1) != 0;
            break;
        case scm::eOperation::IsCharWanderPathClear:
        {
            if (!IsPedValid(h))
                return false;
            // SLUS-21423 0x17BDE8 and SLUS-21590 0x199600 probe at the lower
            // endpoint, with up to four samples. SA returns a reason code.
            using CheckPath = unsigned(__cdecl*)(const CVector&, const CVector&, float, int);
            constexpr unsigned blockedSight = 1, clear = 4;
            const auto check = reinterpret_cast<CheckPath>(sa::addr::IsWanderPathClear);
            const auto start = GetPosition(h);
            auto target = xyz(1);
            auto result = check(start, target, F(4), 4);
            // SA can hit the supporting triangle along an exactly coplanar
            // ray. Retry one compressed COL vertex unit above a confirmed
            // floor, preserving the wall, water, drop and height checks.
            if (result == blockedSight && target.z < start.z)
            {
                constexpr float unit = 1.f / 128.f;
                bool hit = false;
                using Ground = float(__cdecl*)(float, float, float, bool*, u8**);
                const float floor = reinterpret_cast<Ground>(sa::addr::FindGroundZFor3DCoord)(
                    target.x, target.y, target.z + unit, &hit, nullptr);
                if (hit && std::abs(floor - target.z) < unit)
                {
                    target.z = std::min(start.z, floor + unit);
                    result = check(start, target, F(4), 4);
                }
            }
            test(result == clear);
            break;
        }
        case scm::eOperation::SetCharObjDestroyObject:
        {
            if (!IsPedValid(h) || !IsObjectValid(I(1)))
                return false;
            // SLUS 10BFD8 records the object rather than its current position.
            // Keep the live handle so later bursts can follow a moving object.
            auto& state = m_Peds.m_State[h];
            if (state.destroyObject != I(1))
            {
                state.ClearMovement();
                state.attackTarget = -1;
                state.burstEnd = state.nextAttack = 0;
                state.destroyObject = I(1);
                m_Peds.ProcessObjectAttack(*this, h, state);
            }
            break;
        }
        case scm::eOperation::SetCharObjDestroyCar:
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
        case scm::eOperation::UnknownCharCommand8375:
            // 0041D588 sets the preferred entity at 0x824. The 001F07C0 search
            // picks it first when present in the 20-unit scan, before regular threats.
            if (!IsPedValid(h) || (I(1) != -1 && !IsPedValid(I(1))))
                return false;
            m_Peds.m_State[h].preferredTarget = I(1);
            break;
        case scm::eOperation::CanCharSeeDeadChar:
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
        case scm::eOperation::SetCarObjFleeCar:
        {
            // The PS2 signature is (ped, vehicle) despite the catalog name.
            if (!IsPedValid(h) || !IsVehicleValid(I(1)))
                return false;
            auto point = GetPosition(I(1), true);
            if (m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, h, I(1)))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_CAR_AND_FLEE, h, I(1), point.x, point.y,
                                              point.z);
            else
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_SMART_FLEE_POINT, h, point.x, point.y, point.z,
                                              60.f, -1);
            break;
        }
        case scm::eOperation::SetCharObjFollowCharInFormation:
        {
            if (!IsPedValid(h) || !IsPedValid(I(1)) || I(2) < 0 || I(2) > 8)
                return false;
            auto& state = m_Peds.m_State[h];
            if (state.formationTarget == I(1) && state.formation == I(2))
                break;
            state.ClearMovement();
            state.attackTarget = state.goToTarget = -1;
            state.formationTarget = I(1);
            state.formation = I(2);
            state.nextFormation = 0;
            break;
        }
        case scm::eOperation::SetCharObjGotoCharOnFoot:
        case scm::eOperation::SetCharObjWalkToChar:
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
        case scm::eOperation::SetCharObjAimGunAtChar:
            if (!(IsPedValid(h) && IsPedValid(I(1))))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_AIM_GUN_AT_CHAR, h, I(1), -1);
            break;
        case scm::eOperation::IsCharOnScreen:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_ON_SCREEN, h));
            break;
        case scm::eOperation::IsCharShooting:
            test(IsPedValid(h) && ((h == m_Player.m_nActor && m_bDetonatorUsed) ||
                                   m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_SHOOTING, h)));
            break;
        case scm::eOperation::ClearCharLastDamageEntity:
            if (!(IsPedValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_LAST_DAMAGE_ENTITY, h);
            break;
        case scm::eOperation::SetCharNeverTargetted:
            if (!(IsPedValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_NEVER_TARGETTED, h, I(1));
            break;
        case scm::eOperation::MakeCharInvisible:
            // SLUS-21590 0x41DD94 resets the clump alpha. CPed restores it at
            // 0x1F4D38. The separate 0200 opcode sets persistent visibility.
            return IsPedValid(h) && host::StartPedFadeIn(h);
        case scm::eOperation::UnknownCharSetCommand7528:
        {
            // SLUS 0x2D5E20 changes the six damage protections and the actor's damage flag.
            // SA 0x56E8AB uses these fields too. Leave the global traffic and wanted state alone.
            if (!IsPedValid(h))
                return false;
            auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            auto& physical = *reinterpret_cast<u32*>(ped + sa::addr::PhysicalFlags);
            physical =
                I(1) ? physical & ~sa::addr::PhysicalDamageProofs : physical | sa::addr::PhysicalDamageProofs;
            if (auto player = *reinterpret_cast<u8**>(ped + sa::addr::PedPlayerData))
            {
                auto& flags = *reinterpret_cast<u32*>(player + sa::addr::PlayerDataFlags);
                flags = I(1) & 1 ? flags | sa::addr::PlayerCanBeDamaged : flags & ~sa::addr::PlayerCanBeDamaged;
            }
            break;
        }
        case scm::eOperation::SetCharProofs:
        case scm::eOperation::SetCarProofs:
            if (d.operation == scm::eOperation::SetCharProofs ? !IsPedValid(h) : !IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(d.operation == scm::eOperation::SetCharProofs
                                              ? sa::COMMAND_SET_CHAR_PROOFS
                                              : sa::COMMAND_SET_CAR_PROOFS,
                                          h, I(1), I(2), I(3), I(4), I(5));
            break;
        case scm::eOperation::SetCharOnlyDamagedByPlayer:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_ONLY_DAMAGED_BY_PLAYER, h, I(1));
            break;
        case scm::eOperation::PedtypeRemoveThreat:
            return m_Peds.SetTypeThreats(h, m_Peds.m_TypeThreats[h] & ~u32(I(1)));
        case scm::eOperation::PedtypeAddThreat:
        case scm::eOperation::ClearAllThreatsForPedType:
            return m_Peds.SetTypeThreats(
                h, d.operation == scm::eOperation::PedtypeAddThreat ? m_Peds.m_TypeThreats[h] | u32(I(1)) : 0);
        case scm::eOperation::SetEnterCarRangeMultiplier:
        {
            // SLUS-21590 0x3D51F8 truncates the script float to a signed halfword.
            const float value = F(0);
            if (!std::isfinite(value) || value < -32768.f || value >= 32768.f)
                return false;
            m_Peds.m_nEnterCarRange = int16_t(value);
            break;
        }
        case scm::eOperation::SetThreatReactionRangeMultiplier:
            m_Peds.m_nThreatRange = std::max(1, int(F(0)));
            break;
        case scm::eOperation::IsPlayerWearing:
        {
            if (!IsLcs())
            {
                test(IsScriptPlayer(h) && !_stricmp(m_Player.m_Outfit.c_str(), a[1].val.str.c_str()));
                break;
            }
            // LCS 0505 compares the current ped model. 0663 saves a separate
            // outfit for restoration and can still name the previous clothes.
            const auto& name = a.at(1).val.str;
            const auto outfit = std::find_if(m_OutfitModels.begin(), m_OutfitModels.end(), [&](const auto& item)
                                             { return !_stricmp(item.first.c_str(), name.c_str()); });
            if (!IsScriptPlayer(h) || !IsPedValid(m_Player.m_nActor) || outfit == m_OutfitModels.end())
            {
                test(false);
                break;
            }
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_MODEL, m_Player.m_nActor, sa::tScriptOutput{0});
            test(m_ScriptEngine.GetResult() == outfit->second);
            break;
        }
        case scm::eOperation::WantedStarsAreFlashing:
        {
            auto player = *reinterpret_cast<u8**>(sa::addr::PlayerPed);
            auto data = player ? *reinterpret_cast<u8**>(player + sa::addr::PedPlayerData) : nullptr;
            auto wanted = data ? *reinterpret_cast<u32**>(data) : nullptr;
            if (!wanted)
                return false;
            test(wanted[12] > wanted[11]);
            break;
        }
        case scm::eOperation::UnknownCharSetCommand3747:
        case scm::eOperation::UnknownCharCommand2682:
        case scm::eOperation::UnknownCharSetCommand87c3:
        case scm::eOperation::UnknownCharSetCommand3120:
        case scm::eOperation::UnknownCommand6817:
        case scm::eOperation::UnknownCommand4681:
        case scm::eOperation::SetCharHeedThreats:
        case scm::eOperation::UnknownCommandAc7b:
        case scm::eOperation::UnknownCharCommand2fe6:
        case scm::eOperation::UnknownCharSetCommand7283:
        case scm::eOperation::UnknownCharSetCommandC728:
        case scm::eOperation::UnknownCharSetCommand8319:
        case scm::eOperation::UnknownCharSetCommand6416:
        case scm::eOperation::UnknownCharSetCommand2782:
        case scm::eOperation::SetCharStopShootDontSeekEntity:
        case scm::eOperation::UnknownCharAreaCommand15f2:
        case scm::eOperation::SetCharSearchThreat:
        case scm::eOperation::ClearCharThreatSearch:
        case scm::eOperation::OverrideCharMoveAnim:
        case scm::eOperation::SetAnimGroupForChar:
        case scm::eOperation::GetAnimGroupFromChar:
        case scm::eOperation::SetCharAnim03fb:
        case scm::eOperation::SetCharAnim0220:
        case scm::eOperation::UnknownCharCommand1167:
        case scm::eOperation::SetCharFrightenedInJackedCar:
        case scm::eOperation::UnknownCharCommand2618:
        case scm::eOperation::UnknownCharCommand76f6:
        case scm::eOperation::UnknownCharSetCommand2463:
        case scm::eOperation::SetCharIgnoreThreatsBehindObjects:
        case scm::eOperation::UnknownCharSetCommand2691:
        case scm::eOperation::UnknownCharSetCommand8248:
        case scm::eOperation::UnknownCharSetCommand47e1:
        case scm::eOperation::UnknownCharCommand4384:
        case scm::eOperation::UnknownPlayerCommand4832:
        case scm::eOperation::UnknownCharSetCommand1736:
        case scm::eOperation::UnknownCharUnsetCommand1736:
        case scm::eOperation::UnknownCharClearCommand1736:
        case scm::eOperation::UnknownCharSetCommand4828:
        case scm::eOperation::UnknownCharSetCommand9621:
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
            switch (d.operation)
            {
            // SLUS 0032C2D8 writes bit 6 of the third CPed flag word (0x1D8).
            case scm::eOperation::UnknownCharSetCommand3747:
                flag(state.pedFlags[2], 6, I(1) != 0);
                break;
            case scm::eOperation::UnknownCharCommand2682:
                flag(state.pedFlags[1], 55, I(1) != 0);
                break;
            case scm::eOperation::UnknownCharSetCommand87c3:
                flag(state.pedFlags[0], 31, I(1) != 0);
                break;
            case scm::eOperation::UnknownCharSetCommand3120:
                flag(state.pedFlags[0], 32, I(1) != 0);
                break;
            // SLUS 0x41E494 toggles bit 40 in the third CPed word.
            case scm::eOperation::UnknownCommand6817:
                flag(state.pedFlags[2], 40, I(1) != 0);
                break;
            case scm::eOperation::UnknownCommand4681:
                flag(state.pedFlags[2], 41, I(1) != 0);
                break;
            case scm::eOperation::SetCharHeedThreats:
                flag(state.pedFlags[0], 18, I(1) != 0);
                break;
            case scm::eOperation::UnknownCommandAc7b:
                flag(state.pedFlags[1], 48, I(1) != 0);
                break;
            case scm::eOperation::UnknownCharCommand2fe6:
                flag(state.pedFlags[1], 49, I(1) != 0);
                break;
            case scm::eOperation::UnknownCharSetCommand7283:
                flag(state.pedFlags[2], 11, I(1) != 0);
                break;
            case scm::eOperation::UnknownCharSetCommandC728:
                flag(state.pedFlags[2], 14, I(1) & 1);
                break;
            case scm::eOperation::UnknownCharSetCommand8319:
                // SLUS 0x41E228 takes only bit zero, then updates CPed + 0x1D8.
                flag(state.pedFlags[2], 35, I(1) & 1);
                if (!(I(1) & 1))
                    state.suspendReentry = false;
                state.knockedOff = (ped[sa::addr::PedCombatFlags] & sa::addr::PedKnockedOffBike) != 0;
                break;
            case scm::eOperation::UnknownCharSetCommand6416:
                flag(state.pedFlags[2], 37, I(1) != 0);
                break;
            case scm::eOperation::UnknownCharSetCommand2782:
                flag(state.pedFlags[2], 36, I(1) != 0);
                break;
            case scm::eOperation::SetCharStopShootDontSeekEntity:
                flag(state.pedFlags[0], 41, I(1) != 0);
                break;
            case scm::eOperation::UnknownCharAreaCommand15f2:
                state.minArea = {std::min(F(1), F(3)), std::min(F(2), F(4)), 0.f};
                state.maxArea = {std::max(F(1), F(3)), std::max(F(2), F(4)), 0.f};
                flag(state.pedFlags[2], 4, I(5) != 0);
                flag(state.pedFlags[2], 5, false);
                flag(state.pedFlags[1], 62, F(1) || F(2) || F(3) || F(4));
                break;
            case scm::eOperation::SetCharSearchThreat:
                state.threats |= u32(I(1));
                if (!(state.pedFlags[2] & (1ull << 3)))
                    hate |= u32(I(1));
                break;
            case scm::eOperation::ClearCharThreatSearch:
                state.threats = state.boardingThreats = 0;
                hate = 0;
                break;
            case scm::eOperation::GetAnimGroupFromChar:
            {
                const int scriptGroup = !IsVcs() ? LibertyMoveGroup(group, false) : state.streamedMoveGroup >= 0
                                            ? state.streamedMoveGroup
                                            : m_CutsceneMgr.m_Animations.ToScriptMoveGroup(group);
                if (scriptGroup < 0)
                    return false;
                a[1].Set(scriptGroup);
                break;
            }
            case scm::eOperation::OverrideCharMoveAnim:
                state.overrideMoveGroup = group;
                flag(state.pedFlags[1], 52, true);
                break;
            case scm::eOperation::SetAnimGroupForChar:
            {
                auto& manager = m_CutsceneMgr.m_Animations;
                const bool liberty = IsLcs();
                const int target = liberty ? LibertyMoveGroup(I(1), true) : manager.ToHostMoveGroup(I(1));
                const bool streamed = liberty ? CAnimManager::LibertyMoveClip(I(1), 0) != nullptr
                                              : target < 0 || !CAnimManager::IsMoveGroupLoaded(target);
                const int hostGroup = !liberty && streamed ? manager.ToHostMoveGroup(0) : target;
                if (hostGroup < 0 || !CAnimManager::IsMoveGroupLoaded(hostGroup))
                    return false;
                if (streamed && liberty && !manager.RequestLibertyBlock(ResourcePath("ANIM"), 54, 0))
                    return false;
                if (streamed && !manager.HasMoveClips(I(1), liberty))
                    return false;
                auto clump = *reinterpret_cast<void**>(ped + sa::addr::EntityClump);
                if (state.streamedMoveGroup >= 0 && (!streamed || (liberty && state.streamedMoveGroup != I(1))))
                    manager.UpdateMoveClips(clump, state.streamedMoveGroup, group, liberty, hostGroup);
                state.streamedMoveGroup = streamed ? I(1) : -1;
                group = hostGroup;
                state.moveClipMask = streamed ? manager.UpdateMoveClips(clump, I(1), group, liberty) : 0;
                if (liberty && streamed)
                    m_Scripts.m_Log << "PED_MOVE actor=" << h << " group=" << I(1) << " host=" << hostGroup
                                    << " slots=" << state.moveClipMask << "\n";
                state.overrideMoveGroup = -1;
                flag(state.pedFlags[1], 52, false);
                break;
            }
            case scm::eOperation::SetCharAnim03fb:
            case scm::eOperation::SetCharAnim0220:
            {
                // SLUS-21590 0x20ED50 dispatches wait states through the table
                // at 0x4ABD70. Several handlers share an animation and timer.
                auto waitClip = [](int code)
                {
                    switch (code)
                    {
                    case 13:
                        return 11; // SLUS 0x20F0D0
                    case 14:
                        return 153; // duck_down
                    case 15:
                    case 18:
                        return 157; // handscower
                    case 16:
                        return 15; // idle_taxi
                    case 17:
                        return 156; // handsup
                    case 19:
                        return 14; // idle_chat
                    case 24:
                        return 164; // seat_idle (SLUS 20F2A4)
                    case 28:
                        return 219; // bather
                    default:
                        return -1;
                    }
                };
                const int code = I(1);
                int duration = I(2);
                if (code == 13)
                    duration = 5000; // 0x20F0D8 ignores the optional duration for this state.
                else if (duration < 0 && code != 28)
                    duration = code == 24 ? 25000 + std::rand() % 5000 : 3000;
                if (!state.waitPose.empty() && state.waitState != code)
                    state.EndWaitPose(h);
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
                    if (code == 15 || code == 18)
                    {
                        // A short cower can be renewed every SCM tick. A new
                        // non-interruptible task per update starves movement
                        // when the objective changes. Own the partial pose
                        // only, leaving the primary and combat tasks intact.
                        auto clump = *reinterpret_cast<void**>(ped + sa::addr::EntityClump);
                        if (!clump)
                            return false;
                        auto assoc = reinterpret_cast<tAssociationState*(__cdecl*)(void*, const char*)>(
                            sa::addr::GetAssociation)(clump, name.c_str());
                        if (!assoc)
                        {
                            auto block = reinterpret_cast<void*(__cdecl*)(const char*)>(
                                sa::addr::GetAnimationBlock)("vcposes");
                            auto animation = block ? reinterpret_cast<void*(__cdecl*)(const char*, void*)>(
                                sa::addr::GetAnimation)(name.c_str(), block) : nullptr;
                            if (!animation)
                                return false;
                            assoc = reinterpret_cast<tAssociationState*(__cdecl*)(void*, void*, int)>(
                                sa::addr::AddHierarchyAnimation)(clump, animation, CAnimBlendAssociation::PARTIAL);
                            if (!assoc)
                                return false;
                            assoc->amount = 0.f;
                        }
                        assoc->flags &= ~(CAnimBlendAssociation::REMOVE_ON_BLEND | CAnimBlendAssociation::REMOVE_ON_FINISH);
                        assoc->delta = 4.f;
                        state.waitPose = name;
                    }
                    else
                        m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_PLAY_ANIM_NON_INTERRUPTABLE, h, name.c_str(),
                                                      "vcposes", code == 24 ? 128.f : 4.f,
                                                      int(code == 28 || (clip->flags & 2)), 0, 0, 0, duration);
                }
                else if (const int previous = waitClip(state.waitState); previous >= 0)
                {
                    const auto* clip = m_CutsceneMgr.m_Animations.Find(state.waitState == 28 ? 25 : 0, previous);
                    if (clip &&
                        m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_PLAYING_ANIM, h, clip->clip.c_str()))
                        m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, h);
                }
                state.waitState = code;
                state.waitDuration = duration;
                state.waitUntil = code && duration > 0 ? m_Scripts.m_VM.m_nClock + duration : 0;
                break;
            }
            case scm::eOperation::UnknownCharSetCommand1736:
                state.gangMask |= uint16_t(1u << (I(1) & 31));
                break;
            case scm::eOperation::UnknownCharUnsetCommand1736:
                state.gangMask &= ~uint16_t(1u << (I(1) & 31));
                break;
            case scm::eOperation::UnknownCharClearCommand1736:
                state.gangMask = 0;
                break;
            case scm::eOperation::UnknownCharCommand1167:
                flag(state.pedFlags[1], 53, !I(1));
                break;
            case scm::eOperation::SetCharFrightenedInJackedCar:
                // SLUS-21590 0041B880 toggles two bits at CPed + 0x1D0.
                // SA 0593 is unhandled. Drag and stay are separate commands.
                flag(state.pedFlags[1], 26, I(1) != 0);
                flag(state.pedFlags[1], 54, I(1) != 0);
                break;
            case scm::eOperation::SetCharIgnoreThreatsBehindObjects:
                flag(state.pedFlags[1], 39, I(1));
                break;
            case scm::eOperation::UnknownCharSetCommand2691:
                flag(state.pedFlags[2], 3, I(1) & 1);
                break;
            // SLUS 0x417EA0 controls CPed's forward ground test during Seek.
            case scm::eOperation::UnknownCharSetCommand8248:
                flag(state.pedFlags[0], 33, I(1));
                break;
            case scm::eOperation::UnknownCharSetCommand47e1:
                // SLUS-21590 0x41DA70 changes the same CEntity collision bit
                // as SET_OBJECT_COLLISION at 0x30F9F8. SA uses a different bit.
                flag(state.entityFlags, 9, I(1));
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COLLISION, h, int(I(1) != 0));
                break;
            case scm::eOperation::UnknownPlayerCommand4832:
                if (h != m_Player.m_nActor)
                    return false;
                flag(state.playerFlags, 53, I(1));
                break;
            case scm::eOperation::UnknownCharSetCommand4828:
                flag(state.combatFlags, 33, I(1));
                break;
            case scm::eOperation::UnknownCharSetCommand9621:
                flag(state.pedFlags[2], 29, I(1));
                break;
            case scm::eOperation::UnknownCharCommand4384:
                flag(state.pedFlags[0], 30, I(1));
                flag(state.pedFlags[0], 32, I(2));
                flag(state.pedFlags[0], 31, I(3));
                break;
            case scm::eOperation::UnknownCharSetCommand2463:
                state.combatMode = I(1);
                break;
            case scm::eOperation::UnknownCharCommand2618:
                state.attackInterval = I(1);
                break;
            case scm::eOperation::UnknownCharCommand76f6:
                state.burstDuration = I(1);
                break;
            default:
                return false;
            }
            break;
        }
        case scm::eOperation::MoveChar:
        {
            // SLUS 419B58 calls 2FDEA8 to shuffle the front passenger into
            // the driver's seat. SA owns the transition and its animation.
            if (!IsPedValid(h))
                return false;
            if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, h))
                break;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, h, sa::tScriptOutput{0});
            const int car = m_ScriptEngine.GetResult();
            if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, car))
                return false;
            if (CVehicle::GetPassenger(car, 0) != h)
                break;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, car, sa::tScriptOutput{0});
            if (m_ScriptEngine.GetResult() < 0)
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_SHUFFLE_TO_NEXT_CAR_SEAT, h, car);
            break;
        }
        case scm::eOperation::GetCharInCarPassengerSeat:
            if (!IsVehicleValid(h))
                return false;
            a[2].Set(CVehicle::GetPassenger(h, I(1)));
            break;
        case scm::eOperation::MarkCharAsNoLongerNeeded:
        case scm::eOperation::RemoveCharElegantly:
            if (h == m_Player.m_nActor)
                return false;
            if (IsPedValid(h))
                m_ScriptEngine.ExecuteCommand(d.operation == scm::eOperation::RemoveCharElegantly
                                                  ? sa::COMMAND_REMOVE_CHAR_ELEGANTLY
                                                  : sa::COMMAND_MARK_CHAR_AS_NO_LONGER_NEEDED,
                                              h);
            // Releasing mission ownership does not invalidate a pool reference.
            // The original script can issue a final task before SA streams the ped out.
            if (d.operation == scm::eOperation::MarkCharAsNoLongerNeeded && m_Peds.m_Peds.Contains(h))
                m_Peds.m_Peds.Register(h, 0);
            else
            {
                m_Peds.m_Attached.erase(h);
                m_Peds.m_State.erase(h);
                m_Peds.m_Running.erase(h);
                m_Peds.m_Peds.Remove(h);
            }
            break;
        case scm::eOperation::PointCameraAtChar:
        case scm::eOperation::SetCharCantBeDraggedOut:
        case scm::eOperation::SetCharUsePednodeSeek:
        case scm::eOperation::CharWalkTo:
        case scm::eOperation::SetCharObjRunToCoord:
        case scm::eOperation::SetCharObjSprintToCoord:
        case scm::eOperation::SetCharObjFleeOnFootTillSafe:
        case scm::eOperation::SetCharObjFleeCharOnFootAlways:
        case scm::eOperation::CharExitCar:
        case scm::eOperation::SetCharObjWaitInCar:
        case scm::eOperation::WarpCharIntoCar:
        case scm::eOperation::WarpCharIntoCarAsPassenger:
        {
            if (!IsPedValid(h))
                return false;
            auto& engine = m_ScriptEngine;
            auto& flags = m_Peds.m_State[h].pedFlags[0];
            switch (d.operation)
            {
            case scm::eOperation::PointCameraAtChar:
                m_Camera.CancelPan();
                if (IsLcs())
                {
                    // SA 0x47C490 substitutes the player's vehicle for the
                    // player. LCS distinguishes AT_CHAR from AT_PLAYER.
                    auto* ped = reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetPed)(h);
                    reinterpret_cast<void(__thiscall*)(void*, void*, int, int, int)>(sa::addr::TakeControl)(
                        reinterpret_cast<void*>(sa::addr::TheCamera), ped, I(1), I(2), 1);
                }
                else
                    engine.ExecuteCommand(sa::COMMAND_POINT_CAMERA_AT_CHAR, h, I(1), I(2));
                break;
            case scm::eOperation::SetCharCantBeDraggedOut:
                engine.ExecuteCommand(sa::COMMAND_SET_CHAR_CANT_BE_DRAGGED_OUT, h, I(1));
                break;
            case scm::eOperation::SetCharUsePednodeSeek:
                flags = I(1) ? flags | (1u << 30) : flags & ~uint64_t(1u << 30);
                break;
            case scm::eOperation::CharWalkTo:
            case scm::eOperation::SetCharObjRunToCoord:
            case scm::eOperation::SetCharObjSprintToCoord:
            {
                auto& state = m_Peds.m_State[h];
                int speed = d.operation == scm::eOperation::SetCharObjSprintToCoord ? 7 : 6;
                if (d.operation == scm::eOperation::CharWalkTo && !m_Peds.m_Running.contains(h))
                    speed = 4;
                const auto position = GetPosition(h);
                // LCS CPed::SetObjective preserves an active movement task to
                // the same point. Resubmitting a task each frame restarts SA's
                // turn and acceleration, especially at a stopped car's door.
                if (!IsVcs() && state.seekingCoordinate && state.coordinateSpeed == speed &&
                    state.destination.x == F(1) && state.destination.y == F(2))
                {
                    const auto current = state.ShouldUsePathNodes(position) ? sa::COMMAND_TASK_FOLLOW_PATH_NODES_TO_COORD
                                                                           : sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD;
                    engine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, h, int(current), sa::tScriptOutput{0});
                    if (engine.GetResult() != 7)
                        break;
                }
                state.StartMovement(F(1), F(2));
                state.coordinateSpeed = speed;
                const auto task = state.ShouldUsePathNodes(position) ? sa::COMMAND_TASK_FOLLOW_PATH_NODES_TO_COORD
                                                                     : sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD;
                engine.ExecuteCommand(task, h, F(1), F(2), position.z, speed, -1);
                break;
            }
            case scm::eOperation::SetCharObjFleeOnFootTillSafe:
            {
                const auto p = GetPosition(h);
                engine.ExecuteCommand(sa::COMMAND_TASK_SMART_FLEE_POINT, h, p.x, p.y, p.z, 60.f, -1);
                break;
            }
            case scm::eOperation::SetCharObjFleeCharOnFootAlways:
                if (!IsPedValid(I(1)))
                    return false;
                engine.ExecuteCommand(sa::COMMAND_TASK_SMART_FLEE_CHAR, h, I(1), 9999.f, -1);
                break;
            case scm::eOperation::CharExitCar:
                engine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_ANY_CAR, h);
                break;
            case scm::eOperation::SetCharObjWaitInCar:
                engine.ExecuteCommand(sa::COMMAND_SET_CHAR_STAY_IN_CAR_WHEN_JACKED, h, 1);
                break;
            case scm::eOperation::WarpCharIntoCar:
            case scm::eOperation::WarpCharIntoCarAsPassenger:
                if (!IsVehicleValid(I(1)))
                    return false;
                if (d.operation == scm::eOperation::WarpCharIntoCar)
                    engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, h, I(1));
                else
                    engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR_AS_PASSENGER, h, I(1), I(2));
                break;
            default:
                return false;
            }
            break;
        }
        case scm::eOperation::HasCharBeenDamagedByWeapon:
        {
            // 0x416328 compares the last damage type. 49 and 50 use the
            // melee and weapon classes in 0x258E60, not inventory slots.
            const int kind = I(1) < 0 ? I(1) : CWeapon::DamageType(I(1), IsLcs());
            if (kind < 0 && I(1) >= 0)
                return false;
            test(IsPedValid(h) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_CHAR_BEEN_DAMAGED_BY_WEAPON, h, kind));
            break;
        }
        case scm::eOperation::UnknownCommand7441:
            if (!IsPedValid(h))
                return false;
            m_Peds.m_State[h].pathSearchRadius = static_cast<std::int8_t>(I(1));
            break;
        case scm::eOperation::UnknownPlayerCommand6421:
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
        case scm::eOperation::SetCharAccuracy:
            if (!IsPedValid(h))
                return false;
            // SLUS-21590 0x416178 scales the low byte by 1.25 before
            // truncating and storing the capped percentage on the ped.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_ACCURACY, h, std::min(100, u8(I(1)) * 5 / 4));
            break;
        case scm::eOperation::SetCharStayInSamePlace:
        case scm::eOperation::ShutCharUp:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(d.operation == scm::eOperation::ShutCharUp
                                              ? sa::COMMAND_SHUT_CHAR_UP
                                              : sa::COMMAND_SET_CHAR_STAY_IN_SAME_PLACE,
                                          h, I(1));
            break;
        case scm::eOperation::IsCharSittingInCar:
            test(IsPedValid(h) && IsVehicleValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_SITTING_IN_CAR, h, I(1)));
            break;
        case scm::eOperation::SetCharObjEnterCarAsDriver:
        case scm::eOperation::SetCharObjEnterCarAsPassenger:
        {
            if (!IsPedValid(h) || !IsVehicleValid(I(1)))
                return false;
            if (!m_Peds.CanReachCar(*this, h, I(1)))
                break;
            // PS2 scripts refresh this objective each frame. Replacing an active task restarts entry.
            const bool driver = d.operation == scm::eOperation::SetCharObjEnterCarAsDriver;
            const auto task =
                driver ? sa::COMMAND_TASK_ENTER_CAR_AS_DRIVER : sa::COMMAND_TASK_ENTER_CAR_AS_PASSENGER;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, h, int(task), sa::tScriptOutput{0});
            if (m_ScriptEngine.GetResult() == 7)
            {
                if (driver)
                    m_ScriptEngine.ExecuteCommand(task, h, I(1), -1);
                else
                {
                    int seat = -1;
                    if (m_Peds.m_State[h].onlyFrontSeat)
                    {
                        seat = 0;
                        if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_PASSENGER_SEAT_FREE, I(1), seat))
                            break;
                    }
                    else if (m_Peds.m_State[h].onlyRearSeat)
                    {
                        seat = 1;
                        while (seat <= 2 &&
                               !m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_PASSENGER_SEAT_FREE, I(1), seat))
                            ++seat;
                        if (seat > 2)
                            break;
                    }
                    m_ScriptEngine.ExecuteCommand(task, h, I(1), -1, seat);
                }
            }
            break;
        }
        case scm::eOperation::SetCharObjKillCharOnFoot:
        case scm::eOperation::SetCharObjKillCharAnyMeans:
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
                // A turret cannot pursue a target on foot. Keep the upper
                // body aiming while the attachment owns its transform.
                const int slot = actor[sa::addr::PedActiveWeaponSlot];
                if (IsVcs() && m_Peds.m_Attached.contains(h) && h != m_Player.m_nActor && slot < 13)
                {
                    const auto weapon = *reinterpret_cast<int*>(actor + sa::addr::PedWeapons + slot * sa::addr::WeaponSize);
                    const int source = m_ModelInfo.WeaponSource(h, weapon, slot);
                    const auto data = m_ModelInfo.m_SourceWeapons.find(source);
                    if (data != m_ModelInfo.m_SourceWeapons.end() && data->second.fire == 1)
                    {
                        if (state.attackTarget != I(1))
                        {
                            state.attackTarget = I(1);
                            state.nextAttack = state.burstEnd = 0;
                            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_AIM_GUN_AT_CHAR, h, I(1), -1);
                        }
                        break;
                    }
                }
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
        case scm::eOperation::SetCharMaxHealth:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_MAX_HEALTH, h, I(1));
            // LCS 0630 initializes both fields. SA only changes the ceiling.
            if (IsLcs())
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEALTH, h, I(1));
            break;
        case scm::eOperation::SetCharSuffersCriticalHits:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_SUFFERS_CRITICAL_HITS, h, I(1));
            break;
        case scm::eOperation::SetCharCanBeShotInVehicle:
            if (!IsPedValid(h))
                return false;
            m_Peds.m_State[h].canBeShotInVehicle = I(1) != 0;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_CAN_BE_SHOT_IN_VEHICLE, h, I(1));
            break;
        case scm::eOperation::SetCharDropsWeaponsOnDeath:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_DROPS_WEAPONS_WHEN_DEAD, h, I(1));
            break;
        case scm::eOperation::SetCharOnlyAllowedToSitInFront:
            if (!IsPedValid(h))
                return false;
            m_Peds.m_State[h].onlyFrontSeat = I(1) != 0;
            break;
        case scm::eOperation::SetCharOnlyAllowedToSitBehind:
            if (!IsPedValid(h))
                return false;
            m_Peds.m_State[h].onlyRearSeat = I(1) != 0;
            break;
        case scm::eOperation::SetCharStayInCarWhenJacked:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_STAY_IN_CAR_WHEN_JACKED, h, I(1));
            break;
        case scm::eOperation::SetCharCrouch:
            if (!IsPedValid(h) || I(2) < -1)
                return false;
            m_Peds.m_State[h].duckUntil = I(1) && I(2) >= 0 ? m_Scripts.m_VM.m_nClock + I(2) : 0;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_TOGGLE_DUCK, h, I(1));
            break;
        case scm::eOperation::UnknownCharCoordCheckCommand6382:
        {
            // Two edges of the footprint relative to its origin, then vertical extent.
            if (!IsPedValid(h))
                return false;
            test(GetPosition(h).IsWithinAngledArea(xyz(1), {F(4), F(5)}, {F(6), F(7)}, F(8)));
            break;
        }

        case scm::eOperation::SetCharObjGuardSpot:
        case scm::eOperation::SetCharObjGuardArea:
        {
            if (!IsPedValid(h))
                return false;
            // SLUS 0x10BA10 converts the opposite corners to a circular
            // objective centred on the rectangle, using the larger half-extent.
            auto& state = m_Peds.m_State[h];
            const bool spot = d.operation == scm::eOperation::SetCharObjGuardSpot;
            const auto centre = spot ? ResolveScriptGround(xyz(1))
                                     : CVector{(F(1) + F(3)) * .5f, (F(2) + F(4)) * .5f, GetPosition(h).z};
            const float radius = spot ? 5.f : .5f * std::max(std::abs(F(3) - F(1)), std::abs(F(4) - F(2)));
            if (state.guardRadius == radius && state.destination.x == centre.x && state.destination.y == centre.y &&
                (!spot || state.destination.z == centre.z))
                break;
            state.ClearMovement();
            state.attackTarget = state.goToTarget = -1;
            state.burstEnd = state.nextAttack = 0;
            state.destination = centre;
            state.guardRadius = radius;
            state.guardPending = true;
            break;
        }
        case scm::eOperation::SetCharHailTaxi:
        {
            if (!IsPedValid(h))
                return false;
            if (IsLcs())
            {
                const auto* hail = CAnimManager::LibertyWait(16);
                if (!hail || !m_CutsceneMgr.m_Animations.RequestLibertyBlock(ResourcePath("ANIM"), hail->block, 0))
                    return false;
                const auto block = CAnimManager::LibertyBlockName(hail->block);
                m_Peds.m_State[h].ClearMovement();
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_PLAY_ANIM, h, hail->clip, block.c_str(),
                                              4.f, 1, 0, 0, 0, -1);
                break;
            }
            const auto* clip = m_CutsceneMgr.m_Animations.Find(0, 15);
            if (!clip)
                return false;
            if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_ANIMATION_LOADED, "vcposes"))
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_ANIMATION, "vcposes");
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
                if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_ANIMATION_LOADED, "vcposes"))
                    return false;
            }
            // A boarding task must be able to interrupt the idle_taxi gesture.
            m_Peds.m_State[h].ClearMovement();
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_PLAY_ANIM, h, clip->clip.c_str(), "vcposes",
                                          4.f, 1, 0, 0, 0, -1);
            break;
        }
        case scm::eOperation::SetCharObjWaitOnFoot:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_STAND_STILL, h, -1);
            break;
        case scm::eOperation::SetCharRunning:
            if (!IsPedValid(h))
                return false;
            if (I(1))
                m_Peds.m_Running.insert(h);
            else
                m_Peds.m_Running.erase(h);
            break;
        case scm::eOperation::ClearAllCharAnims:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS_IMMEDIATELY, h);
            m_Peds.m_State[h].ClearMovement();
            break;
        case scm::eOperation::RequestAnimation:
        case scm::eOperation::HasAnimationLoaded:
        {
            std::ifstream index(ResourcePath("ANIM") / "blocks.tsv");
            std::string row;
            while (std::getline(index, row))
            {
                std::istringstream fields(row);
                int block;
                std::string name;
                if (!(fields >> block >> name) || _stricmp(name.c_str(), a[0].val.str.c_str()))
                    continue;
                if (d.operation == scm::eOperation::HasAnimationLoaded)
                {
                    test(CAnimManager::IsLibertyBlockLoaded(block));
                    return true;
                }
                return m_CutsceneMgr.m_Animations.RequestLibertyBlock(ResourcePath("ANIM"), block, 0);
            }
            return false;
        }
        case scm::eOperation::LoadNonStandardPedAnimations:
        case scm::eOperation::UnloadNonStandardPedAnimations:
        {
            const auto* animation = CAnimManager::LibertyWait(h);
            if (!animation)
                return false;
            if (d.operation == scm::eOperation::LoadNonStandardPedAnimations)
                return m_CutsceneMgr.m_Animations.RequestLibertyBlock(ResourcePath("ANIM"), animation->block, h);
            m_CutsceneMgr.m_Animations.ReleaseLibertyBlock(h);
            break;
        }
        case scm::eOperation::SetCharWaitStateRepeat:
        case scm::eOperation::SetCharWaitState:
            if (const int code = I(1))
            {
                if (IsLcs() && code >= 4 && code <= 7)
                {
                    // LOOK_PED through FACEOFF_GANG set the wait state without
                    // starting an animation or replacing the character's objective.
                    if (!IsPedValid(h))
                        return false;
                    auto& state = m_Peds.m_State[h];
                    if (state.waitState == 29)
                        break;
                    if (state.waitState && CAnimManager::LibertyWait(state.waitState))
                        m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, h);
                    state.waitState = code;
                    state.waitDuration = -1;
                    state.waitUntil = 0;
                    m_Scripts.m_Log << "PED wait actor=" << h << " state=" << code << std::endl;
                    break;
                }
                if (code == 1 && IsPedValid(h))
                {
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_STAND_STILL, h, 500);
                    auto& state = m_Peds.m_State[h];
                    state.waitState = code;
                    state.waitDuration = 500;
                    state.waitUntil = m_Scripts.m_VM.m_nClock + 500;
                    break;
                }
                const auto* animation = CAnimManager::LibertyWait(code);
                if (!IsPedValid(h) || !animation ||
                    !m_CutsceneMgr.m_Animations.RequestLibertyBlock(ResourcePath("ANIM"), animation->block, 0))
                    return false;
                const auto block = CAnimManager::LibertyBlockName(animation->block);
                auto* entry = reinterpret_cast<void*(__cdecl*)(const char*)>(sa::addr::GetAnimationBlock)(block.c_str());
                if (!entry || !reinterpret_cast<void*(__cdecl*)(const char*, void*)>(sa::addr::GetAnimation)(
                                  animation->clip, entry))
                    return false;
                const bool loop = animation->loop || d.operation == scm::eOperation::SetCharWaitStateRepeat;
                const int duration = I(2);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_PLAY_ANIM_NON_INTERRUPTABLE, h, animation->clip,
                                              block.c_str(), 4.f, int(loop), 0, 0, 0, duration);
                auto& state = m_Peds.m_State[h];
                state.waitState = code;
                state.waitDuration = duration;
                state.waitUntil = duration > 0 ? m_Scripts.m_VM.m_nClock + duration : 0;
                m_Scripts.m_Log << "PED wait actor=" << h << " clip=" << animation->clip << " duration=" << duration
                                << std::endl;
                break;
            }
            [[fallthrough]];
        case scm::eOperation::ClearCharWaitState:
            if (!IsPedValid(h))
                return false;
            {
                auto& state = m_Peds.m_State[h];
                if (state.waitPose.empty() &&
                    (!IsLcs() || (state.waitState && (state.waitState < 4 || state.waitState > 7))))
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, h);
                state.EndWaitPose(h);
            }
            break;
        case scm::eOperation::StopCharLooking:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_LOOK_AT, h);
            break;
        case scm::eOperation::CreateRandomChar:
        case scm::eOperation::CreateRandomCharAsDriver:
        case scm::eOperation::CreateRandomCharAsPassenger:
        {
            if (!a.back().ptr)
                return false;
            if (d.operation == scm::eOperation::CreateRandomChar)
            {
                const auto pos = ResolveScriptGround(xyz(0));
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_RANDOM_CHAR, pos.x, pos.y, pos.z,
                                              sa::tScriptOutput{0});
            }
            else if (d.operation == scm::eOperation::CreateRandomCharAsPassenger)
            {
                if (!IsVehicleValid(h))
                    return false;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_MAXIMUM_NUMBER_OF_PASSENGERS, h,
                                              sa::tScriptOutput{0});
                const int count = m_ScriptEngine.GetResult();
                int seat = I(1) < 0 ? 0 : int(u8(I(1)));
                while (seat < count && !m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_PASSENGER_SEAT_FREE,
                                                                      h, seat))
                {
                    if (I(1) >= 0)
                        break;
                    ++seat;
                }
                if (seat >= count || !m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_PASSENGER_SEAT_FREE,
                                                                     h, seat))
                {
                    a.back().Set(-1);
                    break;
                }
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_RANDOM_CHAR_AS_PASSENGER, h, seat,
                                              sa::tScriptOutput{0});
            }
            else
            {
                if (!IsVehicleValid(h))
                    return false;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_RANDOM_CHAR_AS_DRIVER, h, sa::tScriptOutput{0});
            }
            const int ped = m_ScriptEngine.GetResult();
            if (ped == -1 && d.operation == scm::eOperation::CreateRandomCharAsPassenger)
            {
                a.back().Set(-1);
                break;
            }
            if (ped <= 0 || !m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, ped))
                return false;
            m_Peds.m_Peds.Register(ped, t.m_nOwnerId);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_PED_TYPE, ped, sa::tScriptOutput{0});
            m_Peds.m_State[ped].scriptType = m_ScriptEngine.GetResult();
            a.back().Set(ped);
            break;
        }
        case scm::eOperation::CreateChar:
        {
            const int m = ResolveScriptModel(I(1));
            CStreaming::CModelRequest request(m_ScriptEngine, m, !IsVcs() && m_ModelInfo.IsTwoSidedPed(m));
            Require(m >= 0 && m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, m),
                    "missing pedestrian model " + std::to_string(I(1)));
            // Resolve the script's ground sentinel before deciding whether this
            // is an explicit underground placement. SA already places the feet.
            const auto at = ResolveScriptGround(xyz(2));
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_CHAR, m_Zones.PedType(h, I(1)), m, at.x, at.y, at.z,
                                          sa::tScriptOutput{0});
            savePed(5);
            m_ModelInfo.m_Elements.Bind({eElement::Ped, a[5].ptr->AsInt()}, I(1), m);
            m_Peds.m_State[a[5].ptr->AsInt()].scriptType = h;
            if (int area = GetActiveArea(at))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_AREA_VISIBLE, a[5].ptr->AsInt(),
                                              EntityArea(eElement::Ped, a[5].ptr->AsInt(), area));
            if (HasExplicitHeight(at))
                PlaceDeep(NativeEntity::Ped, a[5].ptr->AsInt(), at);
            break;
        }
        case scm::eOperation::DeleteChar:
            m_Peds.RemoveFromCollectives(h);
            m_Peds.m_State.erase(h);
            m_Peds.m_Attached.erase(h);
            m_Peds.m_Running.erase(h);
            if (m_Peds.m_Peds.Remove(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_CHAR, h);
            break;
        case scm::eOperation::UnknownCommand1693:
            return a.size() == 4 && IsPedValid(h) && m_Peds.ControlHeliGun(*this, h, I(1) != 0, I(2), I(3) != 0);
        case scm::eOperation::UnknownAttachedPlayerSetAngleCommandB516:
        case scm::eOperation::UnknownAttachedPlayerSetAngleCommand1969:
        {
            // SLUS-21590 0x41DB20 and 0x41DBB8 only write the attached player's limits.
            if (!IsPedValid(h))
                return false;
            if (h == m_Player.m_nActor && m_Peds.m_Attached.contains(h))
            {
                auto& limit = d.operation == scm::eOperation::UnknownAttachedPlayerSetAngleCommandB516
                                  ? m_Player.m_fAttachedPitchUp
                                  : m_Player.m_fAttachedPitchDown;
                limit = F(1) * (std::numbers::pi_v<float> / 180.f);
            }
            break;
        }
        case scm::eOperation::AttachPedToCar:
        case scm::eOperation::AttachCharToObject:
        {
            const bool object = d.operation == scm::eOperation::AttachCharToObject;
            if (!IsPedValid(h) || !(object ? IsObjectValid(I(1)) : IsVehicleValid(I(1))))
                return false;
            int w = CWeapon::Resolve(m_ScriptEngine, m_ModelInfo, I(7));
            if (w < 0)
                return false;
            if (m_Peds.m_Attached.contains(h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DETACH_CHAR_FROM_CAR, h);
            // SA 1.0 US CCam (0x5111B7) reads a separate pitch range on bikes.
            // Only 06A7 initializes it. Keep the asymmetric mode 45 limits from
            // SLUS-21423 0x27D510 and SLUS-21590 0x297C54 in the existing clamp.
            constexpr float pitchUp = 60.f, pitchDown = 30.5f;
            constexpr int bike = 9;
            const auto* car = !object && h == m_Player.m_nActor
                                  ? reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(I(1))
                                  : nullptr;
            const bool mountedBike = car && *reinterpret_cast<const int*>(car + sa::addr::VehicleType) == bike;
            if (mountedBike)
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_ATTACH_CHAR_TO_BIKE, h, I(1), F(2), F(3), F(4), I(5),
                                              F(6), pitchUp, w);
            else
                m_ScriptEngine.ExecuteCommand(object ? sa::COMMAND_ATTACH_CHAR_TO_OBJECT
                                                     : sa::COMMAND_ATTACH_CHAR_TO_CAR,
                                              h, I(1), F(2), F(3), F(4), I(5), F(6), w);
            // SA can leave the turret weapon in its slot with zero ammo
            // after detaching. LCS M4 and M60 share the same native action.
            if (w > 0)
                m_ModelInfo.RecordWeapon(h, w, I(7));
            m_Peds.m_Attached.insert(h);
            if (h == m_Player.m_nActor)
            {
                constexpr float radians = std::numbers::pi_v<float> / 180.f;
                m_Player.m_fAttachedPitchUp = mountedBike ? pitchUp * radians : 0.f;
                m_Player.m_fAttachedPitchDown = mountedBike ? pitchDown * radians : 0.f;
                m_Player.m_nAttachedWeaponMode = *reinterpret_cast<const uint16_t*>(sa::addr::PlayerWeaponMode);
                m_Player.m_fInitialGunnerYaw.reset();
                if (mountedBike && unsigned(I(5)) < 4)
                {
                    // Stories starts at zero yaw relative to the mount. SA mode 45
                    // starts on the negative world X axis (US 1.0 0x5117BB).
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_HEADING, I(1), sa::tScriptOutput{0});
                    m_Player.m_fInitialGunnerYaw =
                        (m_ScriptEngine.GetFloatResult(0) + 90.f * (I(5) - 1)) * radians;
                }
            }
            m_Scripts.m_Log << "ATTACH " << h << (object ? " object=" : " vehicle=") << I(1) << " offset=" << F(2)
                            << "," << F(3) << "," << F(4) << " weapon=" << w << "\n"
                            << std::flush;
            break;
        }
        case scm::eOperation::DetachCharFromCar:
            if (IsPedValid(h) && m_Peds.m_Attached.erase(h))
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DETACH_CHAR_FROM_CAR, h);
                if (h == m_Player.m_nActor)
                {
                    m_Player.m_fInitialGunnerYaw.reset();
                    m_Player.m_nAttachedWeaponMode = 0;
                    m_Player.m_fAttachedPitchUp = m_Player.m_fAttachedPitchDown = 0.f;
                }
            }
            break;
        case scm::eOperation::CharSetIdle:
        case scm::eOperation::SetCharObjNoObj:
        case scm::eOperation::StopChar:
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
        case scm::eOperation::TurnCharToFaceCoord:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, h, (xyz(1) - GetPosition(h)).Heading());
            break;
        case scm::eOperation::CharLookAtCharAlways:
            if (!IsPedValid(h) || !IsPedValid(I(1)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_LOOK_AT_CHAR, h, I(1), -1);
            break;
        case scm::eOperation::TurnCharToFaceChar:
            if (!IsPedValid(h) || !IsPedValid(I(1)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, h,
                                          (GetPosition(I(1)) - GetPosition(h)).Heading());
            break;
        case scm::eOperation::IsCharObjNoObj:
        {
            using namespace sa::addr;
            auto actor = IsPedValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(h) : nullptr;
            auto intel = actor ? *reinterpret_cast<u8* const*>(actor + PedIntelligence) : nullptr;
            if (!intel)
                return false;
            // PS2 10C8E0 requires no current or deferred objective. Ignore
            // SA's always-present default task and transient physical responses.
            const auto tasks = reinterpret_cast<void* const*>(intel + IntelligenceTaskManager);
            const auto& state = m_Peds.m_State[h];
            bool busy = tasks[TaskPrimaryNonTemp] || tasks[TaskPrimaryMain] ||
                        state.destroyObject >= 0 || state.guardPending;
            if (!busy && state.pathTask)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, h, state.pathTask,
                                              sa::tScriptOutput{0});
                busy = m_ScriptEngine.GetResult() != 7;
            }
            test(!busy);
            break;
        }
        case scm::eOperation::IsCharObjectivePassed:
            // 0x10B798 reads the completion bit without consuming it.
            test(IsPedValid(h) && (m_Peds.m_State[h].pedFlags[0] & (1ull << 40)));
            break;
        case scm::eOperation::CharFollowPath:
        {
            using namespace sa::addr;
            if (!IsPedValid(h))
                return false;
            auto actor = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(h);
            const auto mode = *reinterpret_cast<const int*>(actor + PedState);
            constexpr int attack = 16, fight = 17;
            if (mode == attack || mode == fight ||
                !reinterpret_cast<bool(__thiscall*)(void*)>(IsPedInControl)(actor))
                break;
            // A path destination uses the ordinary 2D ground query. An ambient
            // ped can finish its task after its collision sector streams out.
            auto target = xyz(1);
            if (target.z == -100.f || target.z <= (IsVcs() ? -250.f : -100.f))
                target.z = reinterpret_cast<float(__cdecl*)(float, float)>(FindGroundZForCoord)(target.x, target.y);
            const auto position = GetPosition(h);
            // The fifth operand is the direct approach radius, not an
            // arrival tolerance. A wall still requires the pedestrian graph.
            auto clear = reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, bool, bool, bool,
                                                        bool, bool, bool, bool)>(GetIsLineOfSightClear);
            const bool direct = (target - position).GetLength() < std::abs(F(4)) &&
                                clear(position, target + CVector{0, 0, 1}, true, true, false, true, false, false, false);
            const auto task = direct ? sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD
                                     : sa::COMMAND_TASK_FOLLOW_PATH_NODES_TO_COORD;
            auto& state = m_Peds.m_State[h];
            state.StartMovement(target.x, target.y);
            state.destination = target;
            state.pathTask = int(task);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, h);
            m_ScriptEngine.ExecuteCommand(task, h, target.x, target.y, target.z, I(5) == 1 ? 6 : 4, 999999);
            break;
        }
        case scm::eOperation::ClearCharFollowPath:
        {
            if (!IsPedValid(h))
                return false;
            auto& state = m_Peds.m_State[h];
            if (state.pathTask)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_SCRIPT_TASK_STATUS, h, state.pathTask,
                                              sa::tScriptOutput{0});
                if (m_ScriptEngine.GetResult() != 7)
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, h);
                state.ClearMovement();
            }
            break;
        }
        default:
            return false;
        }
        return true;
    }
} // namespace stories

namespace stories
{
    bool CWorld::GetRandomCharInArea(scm::CRunningScript& thread, const scm::tScriptCommand& command)
    {
        const auto& a = command.args;
        auto pool = *reinterpret_cast<u8**>(sa::addr::PedPool);
        const bool cops = command.operation == scm::eOperation::GetRandomCopInArea;
        const int result = cops ? 9 : 7;
        if (!pool || !a.at(result).ptr || !m_Player.m_bSpawned)
            return false;
        auto height = [&](int handle)
        {
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_COORDINATES, handle, sa::tScriptOutput{0},
                                          sa::tScriptOutput{1}, sa::tScriptOutput{2});
            return m_ScriptEngine.GetFloatResult(2);
        };
        const float playerZ = height(m_Player.m_nActor);
        const auto flags = *reinterpret_cast<const u8**>(pool + sa::addr::PoolFlags);
        int found = -1;
        for (int i = *reinterpret_cast<const int*>(pool + sa::addr::PoolCapacity) - 1; i > 0; --i)
        {
            if (flags[i] & 0x80)
                continue;
            const int ped = (i << 8) | flags[i];
            if (ped == m_nLastRandomPed || ped == m_Player.m_nActor || m_Peds.m_Peds.Contains(ped))
                continue;
            auto ptr = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(ped);
            if (!ptr || ptr[sa::addr::PedCreatedByOffset] != 1 ||
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) ||
                (!cops && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped)) ||
                !m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_AREA_2D, ped, a[0].AsFloat(), a[1].AsFloat(),
                                               a[2].AsFloat(), a[3].AsFloat(), 0) ||
                std::abs(height(ped) - playerZ) > (cops ? 10.f : 5.f))
                continue;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_PED_TYPE, ped, sa::tScriptOutput{0});
            const int type = m_ScriptEngine.GetResult();
            if (cops)
            {
                if (type != 6)
                    continue;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_MODEL, ped, sa::tScriptOutput{0});
                const int model = m_ScriptEngine.GetResult();
                // SA uses model IDs 280..284 and 288 for local police, 285..287 for special units.
                const int category = model >= 285 && model <= 287                     ? model - 280
                                     : (model >= 280 && model <= 284) || model == 288 ? 4
                                                                                      : 8;
                if (!a[category].AsInt())
                    continue;
            }
            else if (!(((type == 4 || type == 5) && a[4].AsInt()) || ((type >= 7 && type <= 15) && a[5].AsInt()) ||
                       ((type == 20 || type == 22) && a[6].AsInt())))
                continue;
            ptr[sa::addr::PedCreatedByOffset] = 2;
            m_Peds.m_Peds.Register(ped, thread.m_nOwnerId);
            found = m_nLastRandomPed = ped;
            break;
        }
        a[result].Set(found);
        return true;
    }
} // namespace stories
