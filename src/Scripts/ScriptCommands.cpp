#include "World/World.h"
#include "Core/FileMgr.h"
namespace vcs
{
    bool CWorld::ProcessScriptCommand(CRunningScript& t, const tScriptCommand& d)
    {
        auto& a = d.args;
        auto test = [&](bool b) { t.UpdateCompareFlag(b, d.neg); };
        switch (d.op)
        {
        case COMMAND_DISABLE_ACCESS_TO_PAUSE_MENU:
            m_bPauseDisabled = a.at(0).AsInt() != 0;
            break;
        case COMMAND_IS_CURRENT_SCRIPT_A_MISSION:
            test(t.m_nMissionId >= 0);
            break;
        case COMMAND_SET_MAX_WANTED_LEVEL:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_MAX_WANTED_LEVEL, a.at(0).AsInt());
            break;
        case COMMAND_CLEAR_WANTED_LEVEL:
            if (!m_Player.m_bSpawned || a.at(0).AsInt() != m_Player.m_nActor)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_WANTED_LEVEL, m_Player.m_nPlayer);
            break;
        case COMMAND_CREATE_PLAYER:
            CreatePlayer(a);
            break;

        case COMMAND_SET_PLAYER_CONTROL:
            if (m_Player.m_bSpawned)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PLAYER_CONTROL, m_Player.m_nPlayer, a[1].AsInt());
                m_bHandedOff = m_bControlReady && a[1].AsInt() == 1;
                if (m_bHandedOff)
                {
                    m_bSkipPending = false;
                    m_bPadWasDown = false;
                }
                m_Scripts.m_Log << "CONTROL " << a[1].AsInt() << " " << Describe(t, d) << "\n" << std::flush;
            }
            break;
        case COMMAND_SET_FADING_COLOUR:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_FADING_COLOUR, a[0].AsInt(), a[1].AsInt(), a[2].AsInt());
            break;
        case COMMAND_DO_FADE:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_DO_FADE, a[0].AsInt(), a[1].AsInt());
            break;
        case COMMAND_GET_FADING_STATUS:
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_FADING_STATUS));
            break;
        case COMMAND_UNLOCK_THE_COSTUME:
        case COMMAND_LOCK_THE_COSTUME:
        {
            // US 0028B020 / 0028B060 take the low byte and update a 16-bit mask.
            const auto id = u8(a[0].AsInt());
            if (id < 16)
            {
                const uint16_t bit = uint16_t(1u << id);
                if (d.op == COMMAND_UNLOCK_THE_COSTUME)
                    m_Player.m_nUnlockedCostumes |= bit;
                else
                    m_Player.m_nUnlockedCostumes &= ~bit;
            }
            m_Scripts.m_Log << "COSTUME id=" << int(id) << " available=" << m_Player.m_nUnlockedCostumes << "\n";
            break;
        }
        case COMMAND_STORE_PLAYER_OUTFIT:
            m_Player.m_Outfit = a[0].val.str.substr(0, 8);
            break;
        case COMMAND_LOAD_MISSION_TEXT:
            m_CutsceneMgr.LoadMissionText(a[0].val.str);
            m_Scripts.m_Log << "MISSION_TEXT " << a[0].val.str << "\n" << std::flush;
            break;
        case COMMAND_PLAY_BRIDGE_STATUS_MP3:
        case COMMAND_UNKNOWN_AUDIO_COMMAND_7532:
        case COMMAND_UNKNOWN_AUDIO_COMMAND_8451:
        case COMMAND_SWITCH_CAR_RADIO:
        case COMMAND_GET_RADIO_CHANNEL_ALL_VALUES:
        case COMMAND_SET_RADIO_CHANNEL:
        case COMMAND_GET_RADIO_CHANNEL:
            return m_Radio.ProcessAudioCommand(d, m_Peds.m_Attached.contains(m_Player.m_nActor));
        default:
            return m_CutsceneMgr.ProcessCutsceneCommands(t, d);
        }
        return true;
    }
    bool CWorld::ProcessExtendedCommands(CRunningScript& t, const tScriptCommand& d)
    {
        switch (d.op)
        {
        case COMMAND_ADD_BLIP_FOR_COORD_OLD:
        case COMMAND_CHANGE_BLIP_SCALE:
        case COMMAND_ADD_BLIP_FOR_PICKUP:
        case COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_CONTACT_POINT:
        case COMMAND_ADD_SPRITE_BLIP_FOR_CONTACT_POINT:
        case COMMAND_ADD_SPRITE_BLIP_FOR_COORD:
        case COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_COORD:
        case COMMAND_ADD_BLIP_FOR_CAR:
        case COMMAND_ADD_BLIP_FOR_CHAR:
        case COMMAND_ADD_BLIP_FOR_OBJECT:
        case COMMAND_ADD_BLIP_FOR_COORD:
        case COMMAND_CHANGE_BLIP_DISPLAY:
        case COMMAND_REMOVE_BLIP:
        case COMMAND_CHANGE_BLIP_COLOUR:
        case COMMAND_ADD_SPHERE:
        case COMMAND_REMOVE_SPHERE:
        case COMMAND_DRAW_SPHERE:
        case COMMAND_ADD_SPHERE_0172:
        case COMMAND_REMOVE_SPHERE_0172:
        case COMMAND_GENERATE_RANDOM_FLOAT_IN_RANGE:
        case COMMAND_GENERATE_RANDOM_INT_IN_RANGE:
        case COMMAND_ADD_EXPLOSION:
        case COMMAND_CLEAR_SMALL_PRINTS:
        case COMMAND_ADD_SCORE:
        case COMMAND_STORE_SCORE:
        case COMMAND_PLAYER_MADE_PROGRESS:
        case COMMAND_REGISTER_MISSION_PASSED:
        case COMMAND_GET_PLAYER_SAVED_WEAPON:
        case COMMAND_GET_CURRENT_CHAR_WEAPON:
        case COMMAND_FLASH_HUD_OBJECT:
        case COMMAND_MISSION_HAS_FINISHED:
        case COMMAND_GET_TIME_OF_DAY:
        case COMMAND_FORCE_WEATHER:
        case COMMAND_FORCE_WEATHER_NOW:
        case COMMAND_RELEASE_WEATHER:
        case COMMAND_STORE_WEATHER:
        case COMMAND_RESTORE_WEATHER:
        case COMMAND_IS_SCORE_GREATER:
        case COMMAND_STORE_CLOCK:
        case COMMAND_RESTORE_CLOCK:
            return ProcessMissionCommands(t, d);
        case COMMAND_SET_CHAR_PROOFS:
        case COMMAND_SET_CAR_PROOFS:
        case COMMAND_SET_CHAR_ONLY_DAMAGED_BY_PLAYER:
        case COMMAND_UNKNOWN_CHAR_COMMAND_2682:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_87C3:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_3120:
        case COMMAND_UNKNOWN_COMMAND_4681:
        case COMMAND_SET_CHAR_HEED_THREATS:
        case COMMAND_UNKNOWN_COMMAND_AC7B:
        case COMMAND_UNKNOWN_CHAR_COMMAND_2FE6:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_7283:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_6416:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_2782:
        case COMMAND_SET_CHAR_STOP_SHOOT_DONT_SEEK_ENTITY:
        case COMMAND_UNKNOWN_CHAR_AREA_COMMAND_15F2:
        case COMMAND_SET_CHAR_SEARCH_THREAT:
        case COMMAND_CLEAR_CHAR_THREAT_SEARCH:
        case COMMAND_SET_ANIM_GROUP_FOR_CHAR:
        case COMMAND_GET_ANIM_GROUP_FROM_CHAR:
        case COMMAND_SET_CHAR_ANIM_0220:
        case COMMAND_PEDTYPE_REMOVE_THREAT:
        case COMMAND_PEDTYPE_ADD_THREAT:
        case COMMAND_CLEAR_ALL_THREATS_FOR_PED_TYPE:
        case COMMAND_SET_THREAT_REACTION_RANGE_MULTIPLIER:
        case COMMAND_IS_PLAYER_WEARING:
        case COMMAND_WANTED_STARS_ARE_FLASHING:
        case COMMAND_UNKNOWN_CHAR_COMMAND_1167:
        case COMMAND_UNKNOWN_CHAR_COMMAND_2618:
        case COMMAND_UNKNOWN_CHAR_COMMAND_76F6:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_2463:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_2691:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_47E1:
        case COMMAND_UNKNOWN_CHAR_COMMAND_4384:
        case COMMAND_UNKNOWN_PLAYER_COMMAND_4832:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_1736:
        case COMMAND_UNKNOWN_CHAR_UNSET_COMMAND_1736:
        case COMMAND_UNKNOWN_CHAR_CLEAR_COMMAND_1736:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_4828:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_9621:
        case COMMAND_POINT_CAMERA_AT_CHAR:
        case COMMAND_CHAR_EXIT_CAR:
        case COMMAND_GET_CHAR_IN_CAR_PASSENGER_SEAT:
        case COMMAND_WARP_CHAR_INTO_CAR:
        case COMMAND_WARP_CHAR_INTO_CAR_AS_PASSENGER:
        case COMMAND_SET_CHAR_OBJ_SPRINT_TO_COORD:
        case COMMAND_SET_CHAR_OBJ_FLEE_ON_FOOT_TILL_SAFE:
        case COMMAND_MARK_CHAR_AS_NO_LONGER_NEEDED:
        case COMMAND_SET_CHAR_USE_PEDNODE_SEEK:
        case COMMAND_SET_CHAR_OBJ_RUN_TO_COORD:
        case COMMAND_SET_CHAR_OBJ_FLEE_CHAR_ON_FOOT_ALWAYS:
        case COMMAND_SET_CHAR_OBJ_WAIT_IN_CAR:
        case COMMAND_SET_CHAR_CANT_BE_DRAGGED_OUT:
        case COMMAND_SET_CHAR_FRIGHTENED_IN_JACKED_CAR:
        case COMMAND_REMOVE_CHAR_ELEGANTLY:
        case COMMAND_SET_CHAR_ACCURACY:
        case COMMAND_IS_CHAR_SITTING_IN_CAR:
        case COMMAND_SET_CHAR_OBJ_ENTER_CAR_AS_DRIVER:
        case COMMAND_SET_CHAR_OBJ_ENTER_CAR_AS_PASSENGER:
        case COMMAND_SET_CHAR_OBJ_KILL_CHAR_ON_FOOT:
        case COMMAND_SET_CHAR_STAY_IN_SAME_PLACE:
        case COMMAND_SHUT_CHAR_UP:
        case COMMAND_SET_CHAR_OBJ_KILL_CHAR_ANY_MEANS:
        case COMMAND_SET_CHAR_MAX_HEALTH:
        case COMMAND_SET_CHAR_SUFFERS_CRITICAL_HITS:
        case COMMAND_SET_CHAR_CAN_BE_SHOT_IN_VEHICLE:
        case COMMAND_SET_CHAR_STAY_IN_CAR_WHEN_JACKED:
        case COMMAND_SET_CHAR_CROUCH:
        case COMMAND_UNKNOWN_CHAR_COORD_CHECK_COMMAND_6382:
        case COMMAND_SET_CHAR_OBJ_WAIT_ON_FOOT:
        case COMMAND_SET_CHAR_RUNNING:
        case COMMAND_CLEAR_CHAR_WAIT_STATE:
        case COMMAND_STOP_CHAR_LOOKING:
        case COMMAND_CREATE_CHAR:
        case COMMAND_DELETE_CHAR:
        case COMMAND_ATTACH_PED_TO_CAR:
        case COMMAND_DETACH_CHAR_FROM_CAR:
        case COMMAND_CHAR_SET_IDLE:
        case COMMAND_SET_CHAR_OBJ_NO_OBJ:
        case COMMAND_STOP_CHAR:
        case COMMAND_TURN_CHAR_TO_FACE_COORD:
        case COMMAND_CHAR_LOOK_AT_CHAR_ALWAYS:
        case COMMAND_TURN_CHAR_TO_FACE_CHAR:
        case COMMAND_CHAR_WALK_TO:
        case COMMAND_SET_CHAR_OBJ_LEAVE_CAR:
        case COMMAND_SET_CHAR_OBJ_DESTROY_CAR:
        case COMMAND_SET_CHAR_OBJ_WALK_TO_CHAR:
        case COMMAND_SET_CHAR_OBJ_AIM_GUN_AT_CHAR:
        case COMMAND_IS_CHAR_ON_SCREEN:
        case COMMAND_IS_CHAR_SHOOTING:
        case COMMAND_CLEAR_CHAR_LAST_DAMAGE_ENTITY:
        case COMMAND_SET_CHAR_NEVER_TARGETTED:
        case COMMAND_MAKE_CHAR_INVISIBLE:
        case COMMAND_TIE_CHAR:
        case COMMAND_CLEAR_LEADER:
        case COMMAND_CHAR_IN_RANGE_OF_PLAYER:
        case COMMAND_UNDRESS_CHAR:
        case COMMAND_UNKNOWN_COMMAND_7272:
        case COMMAND_GET_RANDOM_CHAR_OF_SPECIFIED_MODEL_IN_AREA_3D:
        case COMMAND_GET_RANDOM_CHAR_IN_AREA_NO_CHECKS:
        case COMMAND_SET_CHAR_PED_STATS_TO:
        case COMMAND_MAKE_CHARS:
        case COMMAND_SET_CHAR_AS_PLAYER_FRIEND:
        case COMMAND_UNKNOWN_CHAR_COMMAND_7845:
        case COMMAND_UNKNOWN_CHAR_AUDIO_COMMAND_8157:
        case COMMAND_SET_CHAR_MONEY:
        case COMMAND_IS_CHAR_MODEL:
        case COMMAND_HAS_CHAR_SPOTTED_CHAR:
        case COMMAND_GET_DEAD_CHAR_PICKUP_COORDS:
        case COMMAND_GET_DEAD_CHAR_COORDINATES:
        case COMMAND_CHAR_WANDER_DIR:
        case COMMAND_SET_CHAR_IN_PLAYERS_GROUP_CAN_FIGHT:
        case COMMAND_SET_CHAR_CROUCH_WHEN_THREATENED:
        case COMMAND_SET_CHAR_CAN_BE_DAMAGED_BY_MEMBERS_OF_GANG:
        case COMMAND_SET_CHAR_CEASE_ATTACK_TIMER:
        case COMMAND_DONT_REMOVE_CHAR:
        case COMMAND_IS_CHAR_STOPPED:
            return ProcessPedCommands(t, d);
        case COMMAND_CREATE_CAR_GENERATOR:
        case COMMAND_SWITCH_CAR_GENERATOR:
        case COMMAND_GET_CAR_HEADING:
        case COMMAND_GET_CAR_SPEED:
        case COMMAND_IS_CAR_DEAD:
        case COMMAND_IS_CAR_UPRIGHT:
        case COMMAND_IS_CAR_IN_WATER:
        case COMMAND_IS_CAR_IN_AIR_PROPER:
        case COMMAND_GET_DRIVER_OF_CAR:
        case COMMAND_SET_CAR_HEAVY:
        case COMMAND_LOCK_CAR_DOORS:
        case COMMAND_EXPLODE_CAR:
        case COMMAND_SET_CAR_HEALTH:
        case COMMAND_GET_CAR_HEALTH:
        case COMMAND_BOAT_GOTO_COORDS:
        case COMMAND_SET_BOAT_CRUISE_SPEED:
        case COMMAND_ANCHOR_BOAT:
        case COMMAND_START_CAR_FIRE:
        case COMMAND_REMOVE_SCRIPT_FIRE:
        case COMMAND_IS_CAR_ON_FIRE:
        case COMMAND_SET_CAR_ONLY_DAMAGED_BY_PLAYER:
        case COMMAND_SET_CAR_MAX_HEALTH:
        case COMMAND_MARK_CAR_AS_NO_LONGER_NEEDED:
        case COMMAND_CREATE_CAR:
        case COMMAND_DELETE_CAR:
        case COMMAND_CAR_SET_IDLE:
        case COMMAND_SET_CAR_TEMP_ACTION:
        case COMMAND_CAR_GOTO_COORDINATES_ACCURATE:
        case COMMAND_CAR_GOTO_COORDINATES:
        case COMMAND_SET_CAR_CRUISE_SPEED:
        case COMMAND_SET_CAR_FORWARD_SPEED:
        case COMMAND_SET_CAR_HEADING:
        case COMMAND_TURN_CAR_TO_FACE_COORD:
        case COMMAND_CREATE_CHAR_INSIDE_CAR:
        case COMMAND_GET_OFFSET_FROM_CAR_IN_WORLD_COORDS:
        case COMMAND_GET_OFFSET_FROM_CHAR_IN_WORLD_COORDS:
        case COMMAND_SET_CAR_DRIVING_STYLE:
        case COMMAND_SET_CAR_MISSION:
        case COMMAND_IS_CAR_HEALTH_GREATER:
        case COMMAND_IS_CAR_STUCK_ON_ROOF:
        case COMMAND_ADD_UPSIDEDOWN_CAR_CHECK:
        case COMMAND_GET_NUMBER_OF_PASSENGERS:
        case COMMAND_GET_MAXIMUM_NUMBER_OF_PASSENGERS:
        case COMMAND_IS_CAR_UPSIDEDOWN:
        case COMMAND_CHANGE_CAR_COLOUR:
        case COMMAND_IS_CAR_ON_SCREEN:
        case COMMAND_GET_CAR_FORWARD_X:
        case COMMAND_GET_CAR_FORWARD_Y:
        case COMMAND_SET_CAR_STATUS:
        case COMMAND_SET_CAR_STRONG:
        case COMMAND_ADD_STUCK_CAR_CHECK:
        case COMMAND_REMOVE_STUCK_CAR_CHECK:
        case COMMAND_IS_CAR_STUCK:
        case COMMAND_SET_CAR_TRACTION:
        case COMMAND_IS_CAR_PASSENGER_SEAT_FREE:
        case COMMAND_SET_CAR_STAY_IN_FAST_LANE:
        case COMMAND_CLEAR_CAR_LAST_WEAPON_DAMAGE:
        case COMMAND_SET_CAR_STRAIGHT_LINE_DISTANCE:
        case COMMAND_POP_CAR_BOOT:
        case COMMAND_CLOSE_ALL_CAR_DOORS:
        case COMMAND_SET_CAN_BURST_CAR_TYRES:
        case COMMAND_CLEAR_CAR_LAST_DAMAGE_ENTITY:
        case COMMAND_SET_VEHICLE_TO_FADE_IN:
        case COMMAND_POP_CAR_BONNET:
        case COMMAND_START_SCRIPT_FIRE:
        case COMMAND_IS_SCRIPT_FIRE_EXTINGUISHED:
        case COMMAND_REMOVE_ALL_SCRIPT_FIRES:
        case COMMAND_CREATE_CHAR_AS_PASSENGER:
        case COMMAND_HAS_CAR_BEEN_DAMAGED_BY_WEAPON:
        case COMMAND_GET_CAR_MAX_HEALTH:
        case COMMAND_SET_CAR_INITIAL_ROTATION_VELOCITY:
        case COMMAND_SET_CAR_INITIAL_VELOCITY:
        case COMMAND_GET_RANDOM_CAR_OF_TYPE_IN_AREA_NO_SAVE:
        case COMMAND_GET_RANDOM_ALIVE_CAR_OF_TYPE_IN_AREA_NO_SAVE:
        case COMMAND_STORE_CAR_COLLIDED_WITH_NO_SAVE:
        case COMMAND_CAR:
        case COMMAND_UNKNOWN_CAR_PATH_COORD_COMMAND_6291:
        case COMMAND_REMOVE_UPSIDEDOWN_CAR_CHECK:
        case COMMAND_DAMAGE_CAR_BOOT:
        case COMMAND_DAMAGE_CAR:
        case COMMAND_MAKE_VEHICLE_INVISIBLE:
        case COMMAND_REMOVE_CAR_FROM_MISSION_CLEANUP_LIST:
        case COMMAND_SET_CAR_VISIBLE:
            return ProcessVehicleCommands(t, d);
        case COMMAND_OPEN_GARAGE:
        case COMMAND_CLOSE_GARAGE:
        case COMMAND_SET_GARAGE:
        case COMMAND_CHANGE_GARAGE_TYPE:
        case COMMAND_GARAGE_RESPRAY_DONE:
        case COMMAND_SET_GARAGE_DOOR_TYPE_TO_SWING_OPEN:
        case COMMAND_SET_GARAGE_MAX_CARS_TO:
            return m_Garages.ProcessCommand(t, d, m_Scripts.m_Log);
        case COMMAND_SLIDE_OBJECT:
        case COMMAND_UNKNOWN_OBJECT_SET_COMMAND_7418:
        case COMMAND_SET_OBJECT_HEALTH:
        case COMMAND_IS_OBJECT_STILL_ALIVE:
        case COMMAND_HAS_OBJECT_BEEN_DAMAGED:
        case COMMAND_UNKNOWN_OBJECT_COMMAND_8421:
        case COMMAND_DONT_REMOVE_OBJECT:
        case COMMAND_CREATE_OBJECT:
        case COMMAND_GET_OFFSET_FROM_OBJECT_IN_WORLD_COORDS:
        case COMMAND_CREATE_OBJECT_NO_OFFSET:
        case COMMAND_DELETE_OBJECT:
        case COMMAND_SET_OBJECT_HEADING:
        case COMMAND_DOES_OBJECT_EXIST:
        case COMMAND_SET_OBJECT_DYNAMIC:
        case COMMAND_SET_OBJECT_INITIAL_VELOCITY:
        case COMMAND_SET_CAR_MODEL_COMPONENTS:
        case COMMAND_ADD_TO_OBJECT_VELOCITY:
        case COMMAND_SORT_OUT_OBJECT_COLLISION_WITH_CAR:
        case COMMAND_FREEZE_OBJECT_POSITION:
        case COMMAND_SET_OBJECT_PROOFS:
        case COMMAND_ATTACH_OBJECT_TO_CAR:
        case COMMAND_DETACH_OBJECT_FROM_CHAR:
        case COMMAND_DETACH_OBJECT_FROM_CAR:
        case COMMAND_MARK_OBJECT_AS_NO_LONGER_NEEDED:
        case COMMAND_SET_OBJECT_INITIAL_ROTATION_VELOCITY:
        case COMMAND_SET_OBJECT_ROTATION:
        case COMMAND_SET_OBJECT_ROTATION_DONT_UPDATE_FRAME:
        case COMMAND_CLEAR_AREA_OF_OBJECTS:
        case COMMAND_ATTACH_OBJECT_TO_CHAR:
        case COMMAND_UNKNOWN_OBJECT_COMMAND_0167:
        case COMMAND_MAKE_OBJECT_TARGETTABLE:
        case COMMAND_GET_OBJECT_ROTATION:
            return ProcessObjectCommands(t, d);
        case COMMAND_UNKNOWN_CAMERA_COMMAND_6E11:
        case COMMAND_UNKNOWN_CAMERA_COMMAND_7521:
        case COMMAND_SHAKE_CAM:
        case COMMAND_SET_NEAR_CLIP:
        case COMMAND_SET_INTERPOLATION_PARAMETERS:
        case COMMAND_SET_FIXED_CAMERA_POSITION:
        case COMMAND_POINT_CAMERA_AT_POINT:
            return ProcessCameraCommands(t, d);
        default:
            return ProcessLocateCommands(t, d);
        }
    }
} // namespace vcs
