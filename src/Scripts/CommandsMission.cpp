#include "Platform/SA/Addresses.h"
#include "World/World.h"
#include <bit>
namespace stories
{
    bool CWorld::ProcessMissionCommands(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        auto& a = d.args;
        int h = a.empty() ? 0 : a[0].AsInt();
        auto I = [&](int i) { return a.at(i).AsInt(); };
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        auto applyColour = [&](int id)
        {
            const auto& style = m_Markers.BlipStyle(id);
            if (!style.colour)
                return;
            constexpr int darkBlue = 2; // CFont ~b~
            const auto blue = reinterpret_cast<u32(__thiscall*)(void*, int)>(sa::addr::GetIntColour)(
                reinterpret_cast<void*>(sa::addr::HudColours), darkBlue);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_COLOUR, id,
                                          std::bit_cast<int>(style.Resolve(IsVcs(), blue)));
        };
        switch (d.operation)
        {
        case scm::eOperation::IsScoreGreater:
            if (!IsScriptPlayer(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_SCORE, m_Player.m_nPlayer, sa::tScriptOutput{0});
            t.UpdateCompareFlag(m_ScriptEngine.GetResult() > I(1), d.neg);
            break;
        case scm::eOperation::StoreClock:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_CLOCK);
            break;
        case scm::eOperation::RestoreClock:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CLOCK);
            break;
        case scm::eOperation::AddShortRangeSpriteBlipForContactPoint:
        case scm::eOperation::AddSpriteBlipForContactPoint:
        case scm::eOperation::AddSpriteBlipForCoord:
        case scm::eOperation::AddShortRangeSpriteBlipForCoord:
        {
            if (a.size() != 5 || !a[4].ptr)
                return false;
            auto point = CVector{F(0), F(1), F(2)};
            if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z))
                return false;
            const auto slot = m_Radar.Resolve(I(3), t, d);
            // VCS uses separate spheres (0248/0249). LCS 02AC owns both the blip and cylinder.
            auto op = d.operation == scm::eOperation::AddShortRangeSpriteBlipForContactPoint
                          ? sa::COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_CONTACT_POINT
                      : d.operation == scm::eOperation::AddShortRangeSpriteBlipForCoord
                          ? sa::COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_COORD
                      : d.operation == scm::eOperation::AddSpriteBlipForContactPoint
                          ? sa::COMMAND_ADD_SPRITE_BLIP_FOR_CONTACT_POINT
                          : sa::COMMAND_ADD_SPRITE_BLIP_FOR_COORD;
            m_ScriptEngine.ExecuteCommand(op, point.x, point.y, point.z, slot, sa::tScriptOutput{0});
            int id = m_ScriptEngine.GetResult();
            Require(id != -1, "SA radar trace allocation");
            if (!IsVcs() && d.operation == scm::eOperation::AddSpriteBlipForContactPoint)
            {
                m_Markers.AddLcsPoint(id, t.m_nOwnerId, point, m_nArea, CScriptMarkers::eLcsPoint::Contact);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_DISPLAY, id, m_Markers.SetDisplay(id, 3));
            }
            else
            {
                m_Markers.AddBlip(id, t.m_nOwnerId, nullptr, m_nArea, &point);
                if (d.operation == scm::eOperation::AddSpriteBlipForContactPoint ||
                    d.operation == scm::eOperation::AddShortRangeSpriteBlipForContactPoint)
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_DISPLAY, id, 2);
            }
            a[4].Set(id);
            if (m_Radar.m_Created.emplace(d.pc, id & 0xffff).second)
                m_Scripts.m_Log << "RADAR sprite=" << I(3) << " slot=" << slot << " handle=" << id
                                << " pos=" << point.x << "," << point.y << "," << point.z << " " << Describe(t, d)
                                << "\n"
                                << std::flush;
            break;
        }
        case scm::eOperation::ChangeBlipScale:
            // SLUS-21423 0x119518 discards stale generations. The final
            // checkpoint can retire the preview before its last style update.
            if (!m_Markers.HasBlip(h))
                return IsLcs();
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_SCALE, h, I(1));
            break;
        case scm::eOperation::AddToggleableBlipForCoord:
            return m_Radar.m_MapBlips.Add(h, F(1), F(2));
        case scm::eOperation::AddBlipForPickup:
        case scm::eOperation::AddBlipForCoordOld:
        case scm::eOperation::AddBlipForCar:
        case scm::eOperation::AddBlipForChar:
        case scm::eOperation::AddBlipForObject:
        case scm::eOperation::AddBlipForCoord:
        {
            if (!a.back().ptr)
                return false;
            CVector dest;
            if (d.operation == scm::eOperation::AddBlipForPickup)
            {
                if (!m_Pickups.Contains(h))
                    return false;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_BLIP_FOR_PICKUP, h, sa::tScriptOutput{0});
            }
            else if (d.operation == scm::eOperation::AddBlipForCoordOld)
            {
                if (a.size() != 6)
                    return false;
                dest = {F(0), F(1), F(2)};
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_BLIP_FOR_COORD_OLD, F(0), F(1), F(2), I(3), I(4),
                                              sa::tScriptOutput{0});
            }
            else if (d.operation == scm::eOperation::AddBlipForCoord)
            {
                dest = {F(0), F(1), F(2)};
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_BLIP_FOR_COORD, F(0), F(1), F(2),
                                              sa::tScriptOutput{0});
            }
            else if (d.operation == scm::eOperation::AddBlipForObject)
            {
                if (!IsObjectValid(h))
                    return false;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_BLIP_FOR_OBJECT, h, sa::tScriptOutput{0});
            }
            else
            {
                if (d.operation == scm::eOperation::AddBlipForCar ? !IsVehicleValid(h) : !IsPedValid(h))
                    return false;
                m_ScriptEngine.ExecuteCommand(d.operation == scm::eOperation::AddBlipForCar
                                                  ? sa::COMMAND_ADD_BLIP_FOR_CAR
                                                  : sa::COMMAND_ADD_BLIP_FOR_CHAR,
                                              h, sa::tScriptOutput{0});
            }
            int id = m_ScriptEngine.GetResult();
            a.back().Set(id);
            if (id != -1 && d.operation == scm::eOperation::AddBlipForChar)
                m_Markers.AddPedBlip(id, t.m_nOwnerId, h);
            else if (id != -1 && !IsVcs() && d.operation == scm::eOperation::AddBlipForCoord)
                m_Markers.AddLcsPoint(id, t.m_nOwnerId, dest, m_nArea, CScriptMarkers::eLcsPoint::Coordinate);
            else if (id != -1)
                m_Markers.AddBlip(id, t.m_nOwnerId,
                                  d.operation == scm::eOperation::AddBlipForCoord && t.m_bMissionScoped ? &dest
                                                                                                        : nullptr,
                                  m_nArea,
                                  d.operation == scm::eOperation::AddBlipForCoord ||
                                          d.operation == scm::eOperation::AddBlipForCoordOld
                                      ? &dest
                                      : nullptr);
            if (id != -1 && d.operation == scm::eOperation::AddBlipForCoordOld)
            {
                m_Markers.BlipStyle(id).colour = I(3);
                applyColour(id);
            }
            m_Scripts.m_Log << "BLIP " << id << " " << Describe(t, d) << "\n" << std::flush;
            break;
        }
        case scm::eOperation::RemoveBlip:
            if (m_Markers.RemoveBlip(h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_BLIP, h);
            break;
        case scm::eOperation::DimBlip:
            if (m_Markers.HasBlip(h))
            {
                auto& style = m_Markers.BlipStyle(h);
                style.bright = I(1) != 1;
                reinterpret_cast<void(__cdecl*)(int, int)>(sa::addr::ChangeBlipBrightness)(h, style.bright);
                applyColour(h);
            }
            break;
        case scm::eOperation::SetNavigationArrow:
            m_Markers.m_NavigationTarget = ResolveScriptGround({F(0), F(1), F(2)});
            break;
        case scm::eOperation::ClearNavigationArrow:
            m_Markers.m_NavigationTarget.reset();
            break;
        case scm::eOperation::DrawCheckpointWithAlpha:
            // SLUS 0x4063B8 requests a type 8 ring. Operand 10 is size, not alpha.
            return m_Markers.DrawRing(t.m_nOwnerId, m_nArea, {F(0), F(1), F(2)}, {F(3), F(4), F(5)}, F(9),
                                      {u8(I(6)), u8(I(7)), u8(I(8))});
        case scm::eOperation::DrawCheckpoint:
        case scm::eOperation::CreateCheckpointArrowDeprecated:
        {
            // SLUS 00405C18 and 00405E10 share the location, with distinct RGB and height operands.
            const auto point = ResolveScriptGround({F(0), F(1), F(2)});
            if (!std::isfinite(point.GetLength()))
                return false;
            if (d.operation == scm::eOperation::DrawCheckpoint)
            {
                if (!(F(3) > 0.f && std::isfinite(F(3))))
                    return false;
                auto& marker = m_Markers.Checkpoint(t.m_nOwnerId, m_nArea, point);
                marker.checkpoint = true;
                marker.radius = F(3) * .7f;
                marker.colour = {u8(I(4)), u8(I(5)), u8(I(6))};
                marker.direction = {};
            }
            else
            {
                const auto delta = CVector{F(3), F(4), F(5)} - point;
                const auto length = delta.GetLength();
                if (!std::isfinite(length) || !std::isfinite(F(9)))
                    return false;
                auto& marker = m_Markers.Checkpoint(t.m_nOwnerId, m_nArea, point);
                marker.checkpoint = true;
                marker.arrowColour = {u8(I(6)), u8(I(7)), u8(I(8))};
                marker.arrowHeight = 7.f + F(9);
                marker.direction = length > .001f ? delta * (1.f / length) : CVector{};
            }
            break;
        }
        case scm::eOperation::ChangeBlipDisplay:
            // 0x1155E8 rejects expired radar references before the display
            // write. Never forward a removed generation to SA's trace pool.
            if (!m_Markers.HasBlip(h))
                break;
            if (I(1) < 0 || I(1) > 3)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_DISPLAY, h, m_Markers.SetDisplay(h, I(1)));
            break;
        case scm::eOperation::ChangeBlipColour:
            if (!m_Markers.HasBlip(h))
                return false;
            m_Markers.BlipStyle(h).colour = I(1);
            applyColour(h);
            break;
        case scm::eOperation::AddSphere:
        case scm::eOperation::AddSphere0172:
        case scm::eOperation::DrawSphere:
        {
            CVector position{F(0), F(1), F(2)};
            if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
                !std::isfinite(F(3)) || F(3) <= 0.f)
                return false;
            if (d.operation == scm::eOperation::DrawSphere)
            {
                if (!IsVcs() && position.z <= -100.f)
                    position.z = -1000.f;
                m_Markers.Highlight(t.m_nOwnerId, position, F(3), m_nArea);
                break;
            }
            if (!a[4].ptr)
                return false;
            if (d.operation == scm::eOperation::AddSphere0172)
            {
                a[4].Set(m_Markers.AddAreaSphere(t.m_nOwnerId, position, F(3), m_nArea));
                break;
            }
            if (!IsVcs() && position.z <= -100.f)
                position = ResolveScriptGround(position);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_SPHERE, position.x, position.y, position.z, F(3),
                                          sa::tScriptOutput{0});
            const int id = m_ScriptEngine.GetResult();
            a[4].Set(id);
            if (id != -1)
                m_Markers.AddNativeSphere(id, t.m_nOwnerId, position);
            break;
        }
        case scm::eOperation::RemoveSphere0172:
            m_Markers.RemoveAreaSphere(h);
            break;
        case scm::eOperation::RemoveSphere:
            if (m_Markers.RemoveNativeSphere(h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_SPHERE, h);
            break;

        case scm::eOperation::GenerateRandomFloatInRange:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GENERATE_RANDOM_FLOAT_IN_RANGE, F(0), F(1),
                                          sa::tScriptOutput{0});
            a[2].Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(0)));
            break;
        case scm::eOperation::GenerateRandomInt:
            if (!a.at(0).ptr)
                return false;
            // PS2 CGeneral::GetRandomNumber returns an unsigned 16-bit value.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GENERATE_RANDOM_INT_IN_RANGE, 0, 65536, sa::tScriptOutput{0});
            a[0].Set(m_ScriptEngine.GetResult());
            break;
        case scm::eOperation::GenerateRandomIntInRange:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GENERATE_RANDOM_INT_IN_RANGE, h, I(1), sa::tScriptOutput{0});
            a[2].Set(m_ScriptEngine.GetResult());
            break;
        case scm::eOperation::AddExplosion:
            return AddExplosion({F(0), F(1), F(2)}, I(3));
        case scm::eOperation::ClearSmallPrints:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_SMALL_PRINTS);
            break;

        case scm::eOperation::AddScore:
        {
            if (!IsScriptPlayer(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_SCORE, m_Player.m_nPlayer, sa::tScriptOutput{0});
            int before = m_ScriptEngine.GetResult();
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_SCORE, m_Player.m_nPlayer, I(1));
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_SCORE, m_Player.m_nPlayer, sa::tScriptOutput{0});
            m_Scripts.m_Log << "SCORE before=" << before << " delta=" << I(1)
                            << " after=" << m_ScriptEngine.GetResult() << "\n"
                            << std::flush;
            break;
        }
        case scm::eOperation::StoreScore:
            if (!IsScriptPlayer(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_SCORE, m_Player.m_nPlayer, sa::tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult());
            break;
        case scm::eOperation::PlayerMadeProgress:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_PLAYER_MADE_PROGRESS, h);
            m_Scripts.m_Log << "PROGRESS " << h << "\n" << std::flush;
            break;
        case scm::eOperation::RegisterOddjobMissionPassed:
            // SA 0595 updates the passed count, kill totals and timestamp without replacing the story key.
            // SLUS 0x185100 and 0x184DB8 also call CRestart::CancelOverrideRestart.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REGISTER_ODDJOB_MISSION_PASSED);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CANCEL_OVERRIDE_RESTART);
            m_Scripts.m_Log << "ODDJOB passed " << Describe(t, d) << "\n" << std::flush;
            break;
        case scm::eOperation::RegisterMissionPassed:
        {
            const auto& key = a[0].val.str;
            if (key.empty() || key.size() > 7)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REGISTER_MISSION_PASSED, key.c_str());
            if (IsVcs())
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CANCEL_OVERRIDE_RESTART);
            m_Scripts.m_Log << "REGISTER " << key << " host="
                            << std::string(reinterpret_cast<const char*>(sa::addr::LastMissionPassedName),
                                           key.size())
                            << "\n"
                            << std::flush;
            break;
        }
        case scm::eOperation::GetPlayerSavedWeapon:
        case scm::eOperation::GetCurrentCharWeapon:
        {
            if (!IsPedValid(h))
                return false;
            const int type = CurrentWeaponType(h);
            const int w = m_ModelInfo.WeaponSource(h, type);
            if (w < 0)
                return false;
            a[1].Set(w);
            break;
        }

        case scm::eOperation::FlashHudObject:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_FLASH_HUD_OBJECT, h);
            break;
        case scm::eOperation::MissionHasFinished:
        {
            // VCS 0x254068 calls the same widescreen release as 01AE 0.
            // A cancelled menu can go straight to cleanup without issuing it.
            if (m_nWidescreenOwner && m_nWidescreenOwner == t.m_nOwnerId)
                SetWidescreen(false, 0);
            // LCS CMissionCleanup::Process calls MakePlayerSafe(false), the same
            // release as SET_PLAYER_CONTROL. Leave other control owners alone.
            if (IsLcs() && m_nPlayerControlOwner && m_nPlayerControlOwner == t.m_nOwnerId)
                SetPlayerControl(1, t, d);
            if (m_nAllowedCollisionOwner && m_nAllowedCollisionOwner == t.m_nOwnerId)
            {
                m_AllowedCollision = {};
                m_nAllowedCollisionOwner = 0;
            }
            if (m_nBrakeOwner && m_nBrakeOwner == t.m_nOwnerId)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_APPLY_BRAKES_TO_PLAYERS_CAR, m_Player.m_nPlayer, 0);
                m_nBrakeOwner = 0;
            }
            if (m_nHiddenHudOwner && m_nHiddenHudOwner == t.m_nOwnerId)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DISPLAY_HUD, int(!m_bHudHidden));
                m_nHiddenHudOwner = 0;
            }
            if (m_nDisableSplashOwner == t.m_nOwnerId)
                m_nDisableSplashOwner = 0;
            m_Hud.m_Empire.Release(t.m_nOwnerId);
            if (m_Hud.m_HiddenBy[CHud::AreaName] == t.m_nOwnerId)
                m_Zones.DisplayAreaLabel(true);
            for (auto& owner : m_Hud.m_HiddenBy)
                if (owner == t.m_nOwnerId)
                    owner.reset();
            if (m_Hud.m_nBinocularOwner == t.m_nOwnerId)
                m_Hud.m_nBinocularOwner = 0;
            if (m_nDollarOwner == t.m_nOwnerId)
            {
                m_DollarParticle.SetEnabled(false, nullptr);
                m_nDollarOwner = 0;
            }
            if (m_nBulletRuleOwner == t.m_nOwnerId)
            {
                m_bStopRifleBulletsAtBuildings = false;
                m_nBulletRuleOwner = 0;
            }
            if (m_nScriptScaleOwner == t.m_nOwnerId)
            {
                m_fScriptScale0556 = 1.f;
                m_nScriptScaleOwner = 0;
            }
            if (m_nRemoteOwner == t.m_nOwnerId)
                RestoreRemoteDetonation();
            if (m_nCCTVOwner == t.m_nOwnerId)
                RestoreSecurityCamera();
            if (m_nSteeringDelayOwner == t.m_nOwnerId)
                RestoreSteeringDelay();
            if (m_nTimeScaleOwner == t.m_nOwnerId)
                RestoreTimeScale();
            m_OnscreenTimer.Release(t.m_nOwnerId);
            std::erase_if(m_Counters, [&](const auto& entry) { return entry.second.owner == t.m_nOwnerId; });
            for (int id : m_Pickups.Release(t.m_nOwnerId))
            {
                m_StreetPickups.erase(id);
                m_SavePickups.erase(id);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_PICKUP, id);
            }
            auto released = m_Markers.Release(t.m_nOwnerId);
            for (int id : released.blips)
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_BLIP, id);
            for (int id : released.spheres)
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_SPHERE, id);
            for (int id : m_Fires.Release(t.m_nOwnerId))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_SCRIPT_FIRE, id);
            for (auto& group : m_Peds.m_Collectives)
                if (group.owner == t.m_nOwnerId)
                    group = {};
            for (auto& member : m_Peds.m_AreaMembers)
                if (member.owner == t.m_nOwnerId)
                    member = {};
            std::erase_if(m_Peds.m_Routes, [&](const auto& route) { return route.second.owner == t.m_nOwnerId; });
            for (int id : m_Peds.m_Peds.Release(t.m_nOwnerId))
            {
                m_Peds.RemoveFromCollectives(id);
                m_Peds.m_State.erase(id);
                bool wasAttached = m_Peds.m_Attached.erase(id);
                m_Peds.m_Running.erase(id);
                if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, id))
                    continue;
                if (wasAttached)
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_DETACH_CHAR_FROM_CAR, id);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_CHAR, id);
            }
            m_Winch.Clear(*this, t.m_nOwnerId);
            std::erase_if(m_CutsceneMgr.m_Sounds,
                          [&](const auto& pair) { return pair.second.m_nOwner == t.m_nOwnerId; });
            for (int id : m_Vehicles.m_Cars.Release(t.m_nOwnerId))
            {
                m_Vehicles.m_Boats.erase(id);
                m_Vehicles.m_TankDetonators.erase(id);
                m_Vehicles.m_HealthLimits.erase(id);
                m_Vehicles.m_LastCollision.erase(id);
                m_Vehicles.m_Released.erase(id);
                m_Vehicles.m_Routes.erase(id);
                if (m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, id) &&
                    !m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, m_Player.m_nActor, id))
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_CAR, id);
            }
            for (int id : m_Objects.m_Objects.Release(t.m_nOwnerId))
            {
                m_Objects.m_State.erase(id);
                if (m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_OBJECT_EXIST, id))
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_OBJECT, id);
            }
            for (auto it = m_MissionModels.begin(); it != m_MissionModels.end();)
            {
                const auto current = it++;
                if (current->second.contains(t.m_nOwnerId))
                    ReleaseMissionModel(current->first, t.m_nOwnerId);
            }
            m_Scripts.m_Log << "MISSION cleanup " << t.m_nMissionId << "\n" << std::flush;
            break;
        }

        case scm::eOperation::ForceWeather:
        case scm::eOperation::VcsForceWeatherNow:
            if (!CWeather::IsValid(h))
                return false;
            m_Weather.Set(m_ScriptEngine, h, d.operation == scm::eOperation::VcsForceWeatherNow);
            break;
        case scm::eOperation::ReleaseWeather:
            m_Weather.Set(m_ScriptEngine, -1, false);
            break;
        case scm::eOperation::StoreWeather:
            m_Weather.m_Saved = m_Weather.m_State;
            m_Weather.m_bStored = true;
            break;
        case scm::eOperation::RestoreWeather:
            if (!m_Weather.m_bStored)
                return false;
            m_Weather.Restore(m_ScriptEngine);
            break;

        default:
            return false;
        }
        return true;
    }
} // namespace stories
