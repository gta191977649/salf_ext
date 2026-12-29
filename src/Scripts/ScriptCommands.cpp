#include "World/World.h"
#include "Game/VCS/ScriptCommands.h"
#include "Core/FileMgr.h"
namespace stories
{
    using enum stories::vcs::eScriptCommands;
    bool CWorld::ProcessScriptCommand(scm::CRunningScript& t, const scm::tScriptCommand& d)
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
        case COMMAND_SET_MUSIC_DOES_FADE:
            // Both handlers store the inverse disable flag.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_MUSIC_DOES_FADE, a.at(0).AsInt());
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
        case COMMAND_IS_AUDIO_CHANNEL_PLAYING:
            if (a.size() != 1)
                return false;
            test(m_Radio.IsStreamPlaying(u8(a[0].AsInt())));
            break;
        case COMMAND_UNKNOWN_AUDIO_GET_COMMAND_7219:
            // SLUS 0x367130 reads the current hardware stream, including spatial streams.
            if (a.size() != 1 || !a[0].ptr)
                return false;
            a[0].Set(m_Radio.ToScript(m_Radio.ActiveStreamPosition()));
            break;
        case COMMAND_UNKNOWN_AUDIO_COMMAND_2762:
            return a.size() == 2 && m_Radio.SetStreamPosition(a[0].AsInt(), a[1].AsInt());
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
    bool CWorld::ProcessExtendedCommands(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        switch (d.op)
        {
        case COMMAND_ADD_BLIP_FOR_COORD_OLD:
        case COMMAND_DIM_BLIP:
        case COMMAND_DRAW_CHECKPOINT:
        case COMMAND_CREATE_CHECKPOINT_ARROW_DEPRECATED:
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
        case COMMAND_GET_MINUTES_TO_TIME_OF_DAY:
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
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_7528:
        case COMMAND_SET_CHAR_PROOFS:
        case COMMAND_SET_CAR_PROOFS:
        case COMMAND_SET_CHAR_ONLY_DAMAGED_BY_PLAYER:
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
        case COMMAND_IS_CHAR_ON_FIRE:
        case COMMAND_HAS_CHAR_BEEN_PHOTOGRAPHED:
        case COMMAND_UNKNOWN_CHAR_CHECK_COMMAND_3553:
        case COMMAND_IS_CHAR_SURRENDERING:
        case COMMAND_SET_CHAR_ANIM_0220:
        case COMMAND_PEDTYPE_REMOVE_THREAT:
        case COMMAND_PEDTYPE_ADD_THREAT:
        case COMMAND_CLEAR_ALL_THREATS_FOR_PED_TYPE:
        case COMMAND_SET_ENTER_CAR_RANGE_MULTIPLIER:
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
        case COMMAND_HAS_CHAR_BEEN_DAMAGED_BY_WEAPON:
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
        case COMMAND_IS_CHAR_OBJECTIVE_PASSED:
        case COMMAND_CHAR_WALK_TO:
        case COMMAND_SET_CHAR_OBJ_LEAVE_CAR:
        case COMMAND_SET_COLL_OBJ_DESTROY_CAR:
        case COMMAND_UNKNOWN_COLL_COMMAND_6433:
        case COMMAND_UNKNOWN_COLL_COMMAND_6423:
        case COMMAND_UNKNOWN_COLL_SET_COMMAND_4627:
        case COMMAND_UNKNOWN_COLL_SET_COMMAND_5171:
        case COMMAND_UNKNOWN_COMMAND_1693:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_8248:
        case COMMAND_ATTACH_CHAR_TO_OBJECT:
        case COMMAND_SET_CHAR_OBJ_GUARD_AREA:
        case COMMAND_SET_CHAR_ANIM_03FB:
        case COMMAND_UNKNOWN_PLAYER_COMMAND_6421:
        case COMMAND_UNKNOWN_COMMAND_7441:
        case COMMAND_UNKNOWN_ATTACHED_PLAYER_SET_ANGLE_COMMAND_B516:
        case COMMAND_UNKNOWN_ATTACHED_PLAYER_SET_ANGLE_COMMAND_1969:
        case COMMAND_UNKNOWN_CHAR_COMMAND_7359:
        case COMMAND_IS_CHAR_WANDER_PATH_CLEAR:
        case COMMAND_UNKNOWN_CHAR_CHECK_COMMAND_7892:
        case COMMAND_UNKNOWN_COMMAND_2951:
        case COMMAND_SET_CHAR_OBJ_DESTROY_CAR:
        case COMMAND_CREATE_RANDOM_CHAR:
        case COMMAND_CREATE_RANDOM_CHAR_AS_DRIVER:
        case COMMAND_SET_CHAR_OBJ_GOTO_CHAR_ON_FOOT:
        case COMMAND_SET_CAR_OBJ_FLEE_CAR:
        case COMMAND_UNKNOWN_CHAR_COMMAND_8375:
        case COMMAND_CAN_CHAR_SEE_DEAD_CHAR:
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
        case COMMAND_GET_RANDOM_CHAR_IN_AREA:
        case COMMAND_GET_RANDOM_CHAR_IN_AREA_NO_CHECKS:
        case COMMAND_SET_CHAR_PED_STATS_TO:
        case COMMAND_MAKE_CHARS:
        case COMMAND_SET_CHAR_AS_PLAYER_FRIEND:
        case COMMAND_UNKNOWN_CHAR_COMMAND_7845:
        case COMMAND_NOP_CHAR_VCS_0504:
        case COMMAND_UNKNOWN_CHAR_AUDIO_COMMAND_5171:
        case COMMAND_UNKNOWN_CHAR_AUDIO_COMMAND_8157:
        case COMMAND_SET_CHAR_MONEY:
        case COMMAND_IS_CHAR_MODEL:
        case COMMAND_SET_CHAR_ANSWERING_MOBILE:
        case COMMAND_SET_CHAR_IGNORE_THREATS_BEHIND_OBJECTS:
        case COMMAND_UNKNOWN_CHAR_CHECK_COMMAND_8517:
        case COMMAND_UNKNOWN_IS_SPECIFIED_AREA_FOR_CHAR_SET_UP:
        case COMMAND_HAS_CHAR_SPOTTED_CHAR:
        case COMMAND_GET_DEAD_CHAR_PICKUP_COORDS:
        case COMMAND_GET_DEAD_CHAR_COORDINATES:
        case COMMAND_CHAR_WANDER_DIR:
        case COMMAND_SET_CHAR_IN_PLAYERS_GROUP_CAN_FIGHT:
        case COMMAND_SET_CHAR_CROUCH_WHEN_THREATENED:
        case COMMAND_SET_CHAR_CAN_BE_DAMAGED_BY_MEMBERS_OF_GANG:
        case COMMAND_SET_CHAR_CEASE_ATTACK_TIMER:
        case COMMAND_DONT_REMOVE_CHAR:
        case COMMAND_UNKNOWN_CHAR_COMMAND_5618:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_3747:
        case COMMAND_IS_CHAR_STUCK:
        case COMMAND_IS_CHAR_PED_TYPE:
        case COMMAND_CLEAR_CHAR_LEADERSHIP:
        case COMMAND_SET_CHAR_EVASIVE_DIVE:
        case COMMAND_SET_CHAR_DROWNS_IN_WATER:
        case COMMAND_IS_CHAR_STOPPED:
            return ProcessPedCommands(t, d);
        case COMMAND_CREATE_CAR_GENERATOR:
        case COMMAND_SWITCH_CAR_GENERATOR:
        case COMMAND_GET_CAR_HEADING:
        case COMMAND_GET_CAR_SPEED:
        case COMMAND_IS_CAR_DEAD:
        case COMMAND_IS_CAR_UPRIGHT:
        case COMMAND_IS_CAR_IN_WATER:
        case COMMAND_UNKNOWN_VEHICLE_COMMAND_532C:
        case COMMAND_UNKNOWN_CAR_DOOR_COMMAND_2714:
        case COMMAND_CREATE_ROPE_FOR_CAR:
        case COMMAND_DELETE_ROPE_FROM_CAR:
        case COMMAND_UNKNOWN_GET_OBJECT_FROM_CAR_COMMAND_8457:
        case COMMAND_UNKNOWN_GET_CAR_FROM_CAR_COMMAND_7457:
        case COMMAND_UNKNOWN_OBJECT_SET_COMMAND_5758:
        case COMMAND_UNKNOWN_CAR_SET_COMMAND_5758:
        case COMMAND_UNKNOWN_GET_OBJECT_FROM_CAR_COMMAND_7393:
        case COMMAND_UNKNOWN_CAR_SET_COMMAND_9338:
        case COMMAND_GET_CAR_COLOURS:
        case COMMAND_UNKNOWN_COMMAND_5271:
        case COMMAND_FIRE_HUNTER_GUN:
        case COMMAND_IS_CAR_IN_AIR_PROPER:
        case COMMAND_GET_DRIVER_OF_CAR:
        case COMMAND_SET_CAR_HEAVY:
        case COMMAND_LOCK_CAR_DOORS:
        case COMMAND_EXPLODE_CAR:
        case COMMAND_SET_CAR_HEALTH:
        case COMMAND_GET_CAR_HEALTH:
        case COMMAND_BOAT_STOP:
        case COMMAND_BOAT_GOTO_COORDS:
        case COMMAND_SET_BOAT_CRUISE_SPEED:
        case COMMAND_ANCHOR_BOAT:
        case COMMAND_CAR_WANDER_RANDOMLY:
        case COMMAND_START_CHAR_FIRE:
        case COMMAND_SET_ALL_OCCUPANTS_OF_CAR_LEAVE_CAR:
        case COMMAND_START_CAR_FIRE:
        case COMMAND_REMOVE_SCRIPT_FIRE:
        case COMMAND_IS_CAR_ON_FIRE:
        case COMMAND_SET_CAR_CAN_BE_DAMAGED:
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
        case COMMAND_HELI_GOTO_COORDS:
        case COMMAND_SET_HELI_ORIENTATION:
        case COMMAND_CLEAR_HELI_ORIENTATION:
        case COMMAND_SET_HELI_STABILISER:
        case COMMAND_UNKNOWN_HELI_COMMAND_7314:
        case COMMAND_SET_CAR_AVOID_LEVEL_TRANSITIONS:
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
        case COMMAND_UNKNOWN_CAR_SET_COMMAND_2872:
        case COMMAND_APPLY_VISIBLE_DAMAGE_TO_CAR:
        case COMMAND_IS_CAR_MODEL:
        case COMMAND_IS_CAR_STOPPED:
        case COMMAND_IS_CAR_VISIBLY_DAMAGED:
        case COMMAND_SET_TAXI_LIGHTS:
        case COMMAND_SWITCH_CAR_SIREN:
        case COMMAND_SET_CAR_WATERTIGHT:
        case COMMAND_SET_UPSIDEDOWN_CAR_NOT_DAMAGED:
        case COMMAND_GET_CAR_MODEL:
        case COMMAND_IS_CAR_TYRE_BURST:
        case COMMAND_UNKNOWN_CHAR_SET_COMMAND_9817:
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
        case COMMAND_GIVE_CAR_ALARM:
        case COMMAND_GET_RANDOM_CAR_IN_AREA_NO_SAVE:
        case COMMAND_GET_RANDOM_CAR_OF_TYPE_IN_AREA_NO_SAVE:
        case COMMAND_GET_RANDOM_ALIVE_CAR_OF_TYPE_IN_AREA_NO_SAVE:
        case COMMAND_STORE_CAR_COLLIDED_WITH_NO_SAVE:
        case COMMAND_CAR:
        case COMMAND_UNKNOWN_CAR_PATH_COORD_COMMAND_6291:
        case COMMAND_REMOVE_UPSIDEDOWN_CAR_CHECK:
        case COMMAND_GET_CAR_ROTATION:
        case COMMAND_SET_CAR_ROTATION:
        case COMMAND_PROCESS_CAR_OPEN_DOOR:
        case COMMAND_POP_CAR_BOOT_USING_PHYSICS:
        case COMMAND_DAMAGE_CAR_BOOT:
        case COMMAND_DAMAGE_CAR:
        case COMMAND_MAKE_VEHICLE_INVISIBLE:
        case COMMAND_REMOVE_CAR_FROM_MISSION_CLEANUP_LIST:
        case COMMAND_SET_CAR_VISIBLE:
            return ProcessVehicleCommands(t, d);
        case COMMAND_SET_TARGET_CAR_FOR_MISSION_GARAGE:
        case COMMAND_CAR_INSIDE_GARAGE:
        case COMMAND_GARAGE_CONTAIN_CAR:
        case COMMAND_IS_GARAGE_OPEN:
        case COMMAND_IS_GARAGE_CLOSED:
        case COMMAND_LOCK_GARAGE:
        case COMMAND_OPEN_GARAGE:
        case COMMAND_CLOSE_GARAGE:
        case COMMAND_SET_GARAGE:
        case COMMAND_CHANGE_GARAGE_TYPE:
        case COMMAND_GARAGE_RESPRAY_DONE:
        case COMMAND_SET_GARAGE_DOOR_TYPE_TO_SWING_OPEN:
        case COMMAND_SET_GARAGE_MAX_CARS_TO:
            return m_Garages.ProcessCommand(t, d, m_Scripts.m_Log);
        case COMMAND_ROTATE_OBJECT:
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
        case COMMAND_GET_OBJECT_HEADING:
        case COMMAND_IS_OBJECT_IN_WATER:
        case COMMAND_IS_OBJECT_ON_SCREEN:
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
        case COMMAND_UNKNOWN_COMMAND_4981:
        case COMMAND_UNKNOWN_COMMAND_6282:
        case COMMAND_UNKNOWN_GET_OBJECT_COMMAND_4814:
        case COMMAND_HAS_OBJECT_COLLIDED_WITH_CAR:
        case COMMAND_RESET_CAR_NUM_COLLIDED_ENTITIES:
        case COMMAND_SET_VISIBILITY_OF_CLOSEST_OBJECT_OF_TYPE:
        case COMMAND_SET_OBJECT_RECORDS_COLLISIONS:
        case COMMAND_HAS_OBJECT_COLLIDED_WITH_ANYTHING:
        case COMMAND_GET_OBJECT_ROTATION:
            return ProcessObjectCommands(t, d);
        case COMMAND_UNKNOWN_CAMERA_COMMAND_6E11:
        case COMMAND_UNKNOWN_CAMERA_COMMAND_7521:
        case COMMAND_SHAKE_CAM:
        case COMMAND_GET_CAMERA_VEHICLE_ZOOM_BASE:
        case COMMAND_HAS_PHOTOGRAPH_BEEN_TAKEN:
        case COMMAND_SET_PHOTOGRAPH_HAS_NOT_BEEN_TAKEN:
        case COMMAND_UNKNOWN_COMMAND_7264:
        case COMMAND_CAMERA_LOOK_AT_ENTITY:
        case COMMAND_SET_CAMERA_VEHICLE_ZOOM_BASE:
        case COMMAND_SET_NEAR_CLIP:
        case COMMAND_SET_INTERPOLATION_PARAMETERS:
        case COMMAND_SET_FIXED_CAMERA_POSITION:
        case COMMAND_POINT_CAMERA_AT_POINT:
            return ProcessCameraCommands(t, d);
        default:
            return ProcessLocateCommands(t, d);
        }
    }
} // namespace stories
