#include "Platform/SA/Addresses.h"
#include "Game/VCS/ScriptCommands.h"
#include "World/World.h"
namespace stories
{
    using enum stories::vcs::eScriptCommands;
    bool CWorld::ProcessMissionCommands(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        auto& a = d.args;
        int h = a.empty() ? 0 : a[0].AsInt();
        auto I = [&](int i) { return a.at(i).AsInt(); };
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        switch (d.op)
        {
        case COMMAND_IS_SCORE_GREATER:
            if (h != m_Player.m_nActor)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_SCORE, m_Player.m_nPlayer, sa::tScriptOutput{0});
            t.UpdateCompareFlag(m_ScriptEngine.GetResult() > I(1), d.neg);
            break;
        case COMMAND_STORE_CLOCK:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_CLOCK);
            break;
        case COMMAND_RESTORE_CLOCK:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CLOCK);
            break;
        case COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_CONTACT_POINT:
        case COMMAND_ADD_SPRITE_BLIP_FOR_CONTACT_POINT:
        case COMMAND_ADD_SPRITE_BLIP_FOR_COORD:
        case COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_COORD:
        {
            if (a.size() != 5 || !a[4].ptr)
                return false;
            auto point = CVector{F(0), F(1), F(2)};
            if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z))
                return false;
            const auto slot = m_Radar.Resolve(I(3), t, d);
            // A contact's world cylinder has a separate SCM lifetime (0248/0249).
            auto op = d.op == COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_CONTACT_POINT ?
                      sa::COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_CONTACT_POINT :
                      d.op == COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_COORD ?
                      sa::COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_COORD :
                      d.op == COMMAND_ADD_SPRITE_BLIP_FOR_CONTACT_POINT ?
                      sa::COMMAND_ADD_SPRITE_BLIP_FOR_CONTACT_POINT : sa::COMMAND_ADD_SPRITE_BLIP_FOR_COORD;
            m_ScriptEngine.ExecuteCommand(op, point.x, point.y, point.z, slot, sa::tScriptOutput{0});
            int id = m_ScriptEngine.GetResult();
            Require(id != -1, "SA radar trace allocation");
            if (d.op == COMMAND_ADD_SPRITE_BLIP_FOR_CONTACT_POINT ||
                d.op == COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_CONTACT_POINT)
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_DISPLAY, id, 2);
            m_Markers.AddBlip(id, t.m_nOwnerId, nullptr, m_nArea, &point);
            a[4].Set(id);
            if (m_Radar.m_Created.emplace(d.pc, id & 0xffff).second)
                m_Scripts.m_Log << "RADAR sprite=" << I(3) << " slot=" << slot << " handle=" << id << " pos="
                            << point.x << "," << point.y << "," << point.z << " " << Describe(t, d)
                            << "\n" << std::flush;
            break;
        }
        case COMMAND_CHANGE_BLIP_SCALE:
            if (!m_Markers.HasBlip(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_SCALE, h, I(1));
            break;
        case COMMAND_ADD_BLIP_FOR_PICKUP:
        case COMMAND_ADD_BLIP_FOR_COORD_OLD:
        case COMMAND_ADD_BLIP_FOR_CAR:
        case COMMAND_ADD_BLIP_FOR_CHAR:
        case COMMAND_ADD_BLIP_FOR_OBJECT:
        case COMMAND_ADD_BLIP_FOR_COORD:
        {
            if (!a.back().ptr)
                return false;
            CVector dest;
            if (d.op == COMMAND_ADD_BLIP_FOR_PICKUP)
            {
                if (!m_Pickups.Contains(h))
                    return false;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_BLIP_FOR_PICKUP, h, sa::tScriptOutput{0});
            }
            else if (d.op == COMMAND_ADD_BLIP_FOR_COORD_OLD)
            {
                if (a.size() != 6)
                    return false;
                dest = {F(0), F(1), F(2)};
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_BLIP_FOR_COORD_OLD, F(0), F(1), F(2), I(3), I(4),
                                              sa::tScriptOutput{0});
            }
            else if (d.op == COMMAND_ADD_BLIP_FOR_COORD)
            {
                dest = {F(0), F(1), F(2)};
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_BLIP_FOR_COORD, F(0), F(1), F(2), sa::tScriptOutput{0});
            }
            else if (d.op == COMMAND_ADD_BLIP_FOR_OBJECT)
            {
                if (!IsObjectValid(h))
                    return false;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_BLIP_FOR_OBJECT, h, sa::tScriptOutput{0});
            }
            else
            {
                if (d.op == COMMAND_ADD_BLIP_FOR_CAR ? !IsVehicleValid(h) : !IsPedValid(h))
                    return false;
                m_ScriptEngine.ExecuteCommand(d.op == COMMAND_ADD_BLIP_FOR_CAR ? sa::COMMAND_ADD_BLIP_FOR_CAR
                                                                               : sa::COMMAND_ADD_BLIP_FOR_CHAR,
                                              h, sa::tScriptOutput{0});
            }
            int id = m_ScriptEngine.GetResult();
            a.back().Set(id);
            if (id != -1 && d.op == COMMAND_ADD_BLIP_FOR_CHAR)
                m_Markers.AddPedBlip(id, t.m_nOwnerId, h);
            else if (id != -1)
                m_Markers.AddBlip(id, t.m_nOwnerId,
                                  d.op == COMMAND_ADD_BLIP_FOR_COORD && t.m_bMissionScoped ? &dest : nullptr,
                                  m_nArea, d.op == COMMAND_ADD_BLIP_FOR_COORD || d.op == COMMAND_ADD_BLIP_FOR_COORD_OLD
                                               ? &dest : nullptr);
            m_Scripts.m_Log << "BLIP " << id << " " << Describe(t, d) << "\n" << std::flush;
            break;
        }
        case COMMAND_REMOVE_BLIP:
            if (m_Markers.RemoveBlip(h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_BLIP, h);
            break;
        case COMMAND_DIM_BLIP:
            if (m_Markers.HasBlip(h))
                reinterpret_cast<void(__cdecl*)(int, int)>(sa::addr::ChangeBlipBrightness)(h, I(1) != 1);
            break;
        case COMMAND_DRAW_CHECKPOINT:
        case COMMAND_CREATE_CHECKPOINT_ARROW_DEPRECATED:
        {
            // SLUS 00405C18 and 00405E10 share the location, with distinct RGB and height operands.
            const auto point = ResolveScriptGround({F(0), F(1), F(2)});
            if (!std::isfinite(point.GetLength()))
                return false;
            if (d.op == COMMAND_DRAW_CHECKPOINT)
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
        case COMMAND_CHANGE_BLIP_DISPLAY:
            // 0x1155E8 rejects expired radar references before the display
            // write. Never forward a removed generation to SA's trace pool.
            if (!m_Markers.HasBlip(h))
                break;
            if (I(1) < 0 || I(1) > 3)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_DISPLAY, h, I(1));
            m_Markers.SetDisplay(h, I(1));
            break;
        case COMMAND_CHANGE_BLIP_COLOUR:
            if (!m_Markers.HasBlip(h))
                return false;
            m_Markers.SetPedBlipColour(h, I(1));
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_COLOUR, h, I(1) == 2 ? 3 : I(1) == 6 ? 5 : I(1));
            break;
        case COMMAND_ADD_SPHERE:
        case COMMAND_ADD_SPHERE_0172:
        case COMMAND_DRAW_SPHERE:
        {
            const CVector position{F(0), F(1), F(2)};
            if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
                !std::isfinite(F(3)) || F(3) <= 0.f)
                return false;
            if (d.op == COMMAND_DRAW_SPHERE)
            {
                m_Markers.Highlight(t.m_nOwnerId, position, F(3), m_nArea);
                break;
            }
            if (!a[4].ptr)
                return false;
            if (d.op == COMMAND_ADD_SPHERE_0172)
            {
                a[4].Set(m_Markers.AddAreaSphere(t.m_nOwnerId, position, F(3), m_nArea));
                break;
            }
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_SPHERE, F(0), F(1), F(2), F(3), sa::tScriptOutput{0});
            const int id = m_ScriptEngine.GetResult();
            a[4].Set(id);
            if (id != -1)
                m_Markers.AddNativeSphere(id, t.m_nOwnerId, position);
            break;
        }
        case COMMAND_REMOVE_SPHERE_0172:
            m_Markers.RemoveAreaSphere(h);
            break;
        case COMMAND_REMOVE_SPHERE:
            if (m_Markers.RemoveNativeSphere(h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_SPHERE, h);
            break;

        case COMMAND_GENERATE_RANDOM_FLOAT_IN_RANGE:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GENERATE_RANDOM_FLOAT_IN_RANGE, F(0), F(1),
                                          sa::tScriptOutput{0});
            a[2].Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(0)));
            break;
        case COMMAND_GENERATE_RANDOM_INT_IN_RANGE:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GENERATE_RANDOM_INT_IN_RANGE, h, I(1), sa::tScriptOutput{0});
            a[2].Set(m_ScriptEngine.GetResult());
            break;
        case COMMAND_ADD_EXPLOSION:
            return AddExplosion({F(0), F(1), F(2)}, I(3));
        case COMMAND_CLEAR_SMALL_PRINTS:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_SMALL_PRINTS);
            break;

        case COMMAND_ADD_SCORE:
        {
            if (h != m_Player.m_nActor)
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
        case COMMAND_STORE_SCORE:
            if (h != m_Player.m_nActor)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_SCORE, m_Player.m_nPlayer, sa::tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult());
            break;
        case COMMAND_PLAYER_MADE_PROGRESS:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_PLAYER_MADE_PROGRESS, h);
            m_Scripts.m_Log << "PROGRESS " << h << "\n" << std::flush;
            break;
        case COMMAND_REGISTER_MISSION_PASSED:
        {
            const auto& key = a[0].val.str;
            if (key.empty() || key.size() > 7)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REGISTER_MISSION_PASSED, key.c_str());
            m_Scripts.m_Log << "REGISTER " << key << " host="
                            << std::string(reinterpret_cast<const char*>(sa::addr::LastMissionPassedName),
                                           key.size())
                            << "\n"
                            << std::flush;
            break;
        }
        case COMMAND_GET_PLAYER_SAVED_WEAPON:
        case COMMAND_GET_CURRENT_CHAR_WEAPON:
        {
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, h, sa::tScriptOutput{0});
            int w = CWeapon::ToScript(m_ScriptEngine.GetResult());
            if (w < 0)
                return false;
            a[1].Set(w);
            break;
        }

        case COMMAND_FLASH_HUD_OBJECT:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_FLASH_HUD_OBJECT, h);
            break;
        case COMMAND_MISSION_HAS_FINISHED:
        {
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
            if (m_OnscreenTimer.owner == t.m_nOwnerId)
                m_OnscreenTimer = {};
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
            std::erase_if(m_CutsceneMgr.m_Sounds, [&](const auto& pair)
            {
                return pair.second.m_nOwner == t.m_nOwnerId;
            });
            for (int id : m_Vehicles.m_Cars.Release(t.m_nOwnerId))
            {
                m_Vehicles.m_Boats.erase(id);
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

        case COMMAND_GET_MINUTES_TO_TIME_OF_DAY:
        {
            // SLUS 0x2287A8 truncates both arguments and rolls past midnight only once.
            const int target = 60 * u8(h) + u8(I(1));
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_TIME_OF_DAY, sa::tScriptOutput{0}, sa::tScriptOutput{1});
            const int now = 60 * m_ScriptEngine.GetResult() + m_ScriptEngine.GetResult(1);
            a[2].Set(target - now + (target < now ? 1440 : 0));
            break;
        }
        case COMMAND_GET_TIME_OF_DAY:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_TIME_OF_DAY, sa::tScriptOutput{0}, sa::tScriptOutput{1});
            a[0].Set(m_ScriptEngine.GetResult());
            a[1].Set(m_ScriptEngine.GetResult(1));
            break;
        case COMMAND_FORCE_WEATHER:
        case COMMAND_FORCE_WEATHER_NOW:
            if (!CWeather::IsValid(h))
                return false;
            m_Weather.Set(m_ScriptEngine, h, d.op == COMMAND_FORCE_WEATHER_NOW);
            break;
        case COMMAND_RELEASE_WEATHER:
            m_Weather.Set(m_ScriptEngine, -1, false);
            break;
        case COMMAND_STORE_WEATHER:
            m_Weather.m_Saved = m_Weather.m_State;
            m_Weather.m_bStored = true;
            break;
        case COMMAND_RESTORE_WEATHER:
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
