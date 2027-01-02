#include "World/World.h"
#include "Scripts/CommandsShared.h"
#include "Core/FileMgr.h"
namespace stories
{
    bool CWorld::ProcessScriptCommand(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        if (scm::ProcessSharedCommand(m_ScriptEngine, m_bPauseDisabled, t, d, Profile().story))
            return true;
        auto& a = d.args;
        auto test = [&](bool b) { t.UpdateCompareFlag(b, d.neg); };
        switch (d.operation)
        {
        case scm::eOperation::IsCurrentScriptAMission:
            test(t.m_nMissionId >= 0);
            break;
        case scm::eOperation::VcsClearWantedLevel:
            if (!m_Player.m_bSpawned || a.at(0).AsInt() != m_Player.m_nActor)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_WANTED_LEVEL, m_Player.m_nPlayer);
            break;
        case scm::eOperation::VcsCreatePlayer:
            CreatePlayer(a);
            break;

        case scm::eOperation::SetMusicDoesFade:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_MUSIC_DOES_FADE, a.at(0).AsInt());
            break;
        case scm::eOperation::UnlockTheCostume:
        case scm::eOperation::LockTheCostume:
        {
            // US 0028B020 / 0028B060 take the low byte and update a 16-bit mask.
            const auto id = u8(a[0].AsInt());
            if (id < 16)
            {
                const uint16_t bit = uint16_t(1u << id);
                if (d.operation == scm::eOperation::UnlockTheCostume)
                    m_Player.m_nUnlockedCostumes |= bit;
                else
                    m_Player.m_nUnlockedCostumes &= ~bit;
            }
            m_Scripts.m_Log << "COSTUME id=" << int(id) << " available=" << m_Player.m_nUnlockedCostumes << "\n";
            break;
        }
        case scm::eOperation::VcsStorePlayerOutfit:
            m_Player.m_Outfit = a[0].val.str.substr(0, 8);
            break;
        case scm::eOperation::IsAudioChannelPlaying:
            if (a.size() != 1)
                return false;
            test(m_Radio.IsStreamPlaying(u8(a[0].AsInt())));
            break;
        case scm::eOperation::UnknownAudioGetCommand7219:
            // SLUS 0x367130 reads the current hardware stream, including spatial streams.
            if (a.size() != 1 || !a[0].ptr)
                return false;
            a[0].Set(m_Radio.ToScript(m_Radio.ActiveStreamPosition()));
            break;
        case scm::eOperation::UnknownAudioCommand2762:
            return a.size() == 2 && m_Radio.SetStreamPosition(a[0].AsInt(), a[1].AsInt());
        case scm::eOperation::PlayBridgeStatusMp3:
        case scm::eOperation::UnknownAudioCommand7532:
        case scm::eOperation::UnknownAudioCommand8451:
        case scm::eOperation::SwitchCarRadio:
        case scm::eOperation::GetRadioChannelAllValues:
        case scm::eOperation::SetRadioChannel:
        case scm::eOperation::GetRadioChannel:
            // A script can warp into a car and query or set its tuner before the next frame.
            if (d.operation == scm::eOperation::SetRadioChannel || d.operation == scm::eOperation::GetRadioChannel ||
                d.operation == scm::eOperation::GetRadioChannelAllValues)
                m_Radio.SyncVehicle(*this);
            return m_Radio.ProcessAudioCommand(d, m_Peds.m_Attached.contains(m_Player.m_nActor));
        default:
            return ProcessOperation(t, d);
        }
        return true;
    }
    bool CWorld::ProcessExtendedCommands(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        switch (d.operation)
        {
        case scm::eOperation::AddToggleableBlipForCoord:
        case scm::eOperation::AddBlipForCoordOld:
        case scm::eOperation::DimBlip:
        case scm::eOperation::DrawCheckpointWithAlpha:
        case scm::eOperation::SetNavigationArrow:
        case scm::eOperation::ClearNavigationArrow:
        case scm::eOperation::DrawCheckpoint:
        case scm::eOperation::CreateCheckpointArrowDeprecated:
        case scm::eOperation::ChangeBlipScale:
        case scm::eOperation::AddBlipForPickup:
        case scm::eOperation::AddShortRangeSpriteBlipForContactPoint:
        case scm::eOperation::AddSpriteBlipForContactPoint:
        case scm::eOperation::AddSpriteBlipForCoord:
        case scm::eOperation::AddShortRangeSpriteBlipForCoord:
        case scm::eOperation::AddBlipForCar:
        case scm::eOperation::AddBlipForChar:
        case scm::eOperation::AddBlipForObject:
        case scm::eOperation::AddBlipForCoord:
        case scm::eOperation::ChangeBlipDisplay:
        case scm::eOperation::RemoveBlip:
        case scm::eOperation::ChangeBlipColour:
        case scm::eOperation::AddSphere:
        case scm::eOperation::RemoveSphere:
        case scm::eOperation::DrawSphere:
        case scm::eOperation::AddSphere0172:
        case scm::eOperation::RemoveSphere0172:
        case scm::eOperation::GenerateRandomFloatInRange:
        case scm::eOperation::GenerateRandomInt:
        case scm::eOperation::GenerateRandomIntInRange:
        case scm::eOperation::AddExplosion:
        case scm::eOperation::ClearSmallPrints:
        case scm::eOperation::AddScore:
        case scm::eOperation::StoreScore:
        case scm::eOperation::PlayerMadeProgress:
        case scm::eOperation::RegisterMissionPassed:
        case scm::eOperation::RegisterOddjobMissionPassed:
        case scm::eOperation::GetPlayerSavedWeapon:
        case scm::eOperation::GetCurrentCharWeapon:
        case scm::eOperation::FlashHudObject:
        case scm::eOperation::MissionHasFinished:
        case scm::eOperation::ForceWeather:
        case scm::eOperation::VcsForceWeatherNow:
        case scm::eOperation::ReleaseWeather:
        case scm::eOperation::StoreWeather:
        case scm::eOperation::RestoreWeather:
        case scm::eOperation::IsScoreGreater:
        case scm::eOperation::StoreClock:
        case scm::eOperation::RestoreClock:
            return ProcessMissionCommands(t, d);
        case scm::eOperation::UnknownCharSetCommand7528:
        case scm::eOperation::SetCharProofs:
        case scm::eOperation::SetCarProofs:
        case scm::eOperation::SetCharOnlyDamagedByPlayer:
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
        case scm::eOperation::IsCharOnFire:
        case scm::eOperation::HasCharBeenPhotographed:
        case scm::eOperation::UnknownCharCheckCommand3553:
        case scm::eOperation::IsCharSurrendering:
        case scm::eOperation::SetCharAnim0220:
        case scm::eOperation::PedtypeRemoveThreat:
        case scm::eOperation::PedtypeAddThreat:
        case scm::eOperation::ClearAllThreatsForPedType:
        case scm::eOperation::SetEnterCarRangeMultiplier:
        case scm::eOperation::SetThreatReactionRangeMultiplier:
        case scm::eOperation::IsPlayerWearing:
        case scm::eOperation::WantedStarsAreFlashing:
        case scm::eOperation::UnknownCharCommand1167:
        case scm::eOperation::UnknownCharCommand2618:
        case scm::eOperation::UnknownCharCommand76f6:
        case scm::eOperation::UnknownCharSetCommand2463:
        case scm::eOperation::UnknownCharSetCommand2691:
        case scm::eOperation::UnknownCharSetCommand47e1:
        case scm::eOperation::UnknownCharCommand4384:
        case scm::eOperation::UnknownPlayerCommand4832:
        case scm::eOperation::UnknownCharSetCommand1736:
        case scm::eOperation::UnknownCharUnsetCommand1736:
        case scm::eOperation::UnknownCharClearCommand1736:
        case scm::eOperation::UnknownCharSetCommand4828:
        case scm::eOperation::UnknownCharSetCommand9621:
        case scm::eOperation::PointCameraAtChar:
        case scm::eOperation::CharExitCar:
        case scm::eOperation::GetCharInCarPassengerSeat:
        case scm::eOperation::WarpCharIntoCar:
        case scm::eOperation::WarpCharIntoCarAsPassenger:
        case scm::eOperation::SetCharObjSprintToCoord:
        case scm::eOperation::SetCharObjFleeOnFootTillSafe:
        case scm::eOperation::MarkCharAsNoLongerNeeded:
        case scm::eOperation::SetCharUsePednodeSeek:
        case scm::eOperation::SetCharObjRunToCoord:
        case scm::eOperation::SetCharObjFleeCharOnFootAlways:
        case scm::eOperation::SetCharObjFollowRoute:
        case scm::eOperation::AddRoutePoint:
        case scm::eOperation::ClearRoute:
        case scm::eOperation::AddPedsInAreaToColl:
        case scm::eOperation::SetCollObjFleeOnFootTillSafe:
        case scm::eOperation::SetCollObjFleeCharOnFootAlways:
        case scm::eOperation::SetCollObjFleeCharOnFootTillSafe:
        case scm::eOperation::ClearColl:
        case scm::eOperation::SetCharObjWaitInCar:
        case scm::eOperation::SetCharCantBeDraggedOut:
        case scm::eOperation::SetCharFrightenedInJackedCar:
        case scm::eOperation::RemoveCharElegantly:
        case scm::eOperation::HasCharBeenDamagedByWeapon:
        case scm::eOperation::SetCharAccuracy:
        case scm::eOperation::IsCharSittingInCar:
        case scm::eOperation::SetCharObjEnterCarAsDriver:
        case scm::eOperation::SetCharObjEnterCarAsPassenger:
        case scm::eOperation::SetCharObjKillCharOnFoot:
        case scm::eOperation::SetCharStayInSamePlace:
        case scm::eOperation::ShutCharUp:
        case scm::eOperation::SetCharObjKillCharAnyMeans:
        case scm::eOperation::SetCharMaxHealth:
        case scm::eOperation::SetCharSuffersCriticalHits:
        case scm::eOperation::SetCharCanBeShotInVehicle:
        case scm::eOperation::SetCharDropsWeaponsOnDeath:
        case scm::eOperation::SetCharOnlyAllowedToSitInFront:
        case scm::eOperation::SetCharOnlyAllowedToSitBehind:
        case scm::eOperation::SetCharStayInCarWhenJacked:
        case scm::eOperation::SetCharCrouch:
        case scm::eOperation::UnknownCharCoordCheckCommand6382:
        case scm::eOperation::SetCharObjWaitOnFoot:
        case scm::eOperation::SetCharRunning:
        case scm::eOperation::ClearAllCharAnims:
        case scm::eOperation::LoadNonStandardPedAnimations:
        case scm::eOperation::UnloadNonStandardPedAnimations:
        case scm::eOperation::RequestAnimation:
        case scm::eOperation::HasAnimationLoaded:
        case scm::eOperation::SetCharWaitStateRepeat:
        case scm::eOperation::SetCharWaitState:
        case scm::eOperation::ClearCharWaitState:
        case scm::eOperation::StopCharLooking:
        case scm::eOperation::CreateChar:
        case scm::eOperation::DeleteChar:
        case scm::eOperation::AttachPedToCar:
        case scm::eOperation::DetachCharFromCar:
        case scm::eOperation::CharSetIdle:
        case scm::eOperation::SetCharObjNoObj:
        case scm::eOperation::StopChar:
        case scm::eOperation::TurnCharToFaceCoord:
        case scm::eOperation::CharLookAtCharAlways:
        case scm::eOperation::TurnCharToFaceChar:
        case scm::eOperation::IsCharObjectivePassed:
        case scm::eOperation::IsCharObjNoObj:
        case scm::eOperation::SetCharObjDestroyObject:
        case scm::eOperation::SetCharHailTaxi:
        case scm::eOperation::GetRandomCharInZone:
        case scm::eOperation::SetCharIsChrisCriminal:
        case scm::eOperation::IsCharMale:
        case scm::eOperation::GetNumberOfFollowers:
        case scm::eOperation::IsCharLeavingVehicleToDie:
        case scm::eOperation::MoveChar:
        case scm::eOperation::SetCharBleeding:
        case scm::eOperation::RemoveCharWeaponInSlot:
        case scm::eOperation::VcsGetRandomCharInArea7472:
        case scm::eOperation::CreateRandomCharAsPassenger:
        case scm::eOperation::CharFollowPath:
        case scm::eOperation::ClearCharFollowPath:
        case scm::eOperation::CharWalkTo:
        case scm::eOperation::SetCharObjLeaveCar:
        case scm::eOperation::SetCollObjDestroyCar:
        case scm::eOperation::UnknownCollCommand6433:
        case scm::eOperation::UnknownCollCommand6423:
        case scm::eOperation::UnknownCollSetCommand4627:
        case scm::eOperation::UnknownCollSetCommand5171:
        case scm::eOperation::UnknownCommand1693:
        case scm::eOperation::UnknownCharSetCommand8248:
        case scm::eOperation::AttachCharToObject:
        case scm::eOperation::SetCharObjGuardSpot:
        case scm::eOperation::SetCharObjGuardArea:
        case scm::eOperation::SetCharAnim03fb:
        case scm::eOperation::UnknownPlayerCommand6421:
        case scm::eOperation::UnknownCommand7441:
        case scm::eOperation::UnknownAttachedPlayerSetAngleCommandB516:
        case scm::eOperation::UnknownAttachedPlayerSetAngleCommand1969:
        case scm::eOperation::UnknownCharCommand7359:
        case scm::eOperation::IsCharWanderPathClear:
        case scm::eOperation::UnknownCharCheckCommand7892:
        case scm::eOperation::UnknownCommand2951:
        case scm::eOperation::SetCharObjDestroyCar:
        case scm::eOperation::CreateRandomChar:
        case scm::eOperation::CreateRandomCharAsDriver:
        case scm::eOperation::SetCharObjFollowCharInFormation:
        case scm::eOperation::SetCharObjGotoCharOnFoot:
        case scm::eOperation::SetCarObjFleeCar:
        case scm::eOperation::UnknownCharCommand8375:
        case scm::eOperation::CanCharSeeDeadChar:
        case scm::eOperation::SetCharObjWalkToChar:
        case scm::eOperation::SetCharObjAimGunAtChar:
        case scm::eOperation::IsCharOnScreen:
        case scm::eOperation::IsCharShooting:
        case scm::eOperation::ClearCharLastDamageEntity:
        case scm::eOperation::SetCharNeverTargetted:
        case scm::eOperation::MakeCharInvisible:
        case scm::eOperation::TieChar:
        case scm::eOperation::ClearLeader:
        case scm::eOperation::IsCharInCharsGroup:
        case scm::eOperation::CharInRangeOfPlayer:
        case scm::eOperation::UndressChar:
        case scm::eOperation::UnknownCommand7272:
        case scm::eOperation::GetRandomCharOfSpecifiedModelInArea3d:
        case scm::eOperation::VcsGetRandomCharInArea:
        case scm::eOperation::GetRandomCharInAreaNoChecks:
        case scm::eOperation::SetCharPedStatsTo:
        case scm::eOperation::MakeChars:
        case scm::eOperation::SetCharAsPlayerFriend:
        case scm::eOperation::UnknownCharCommand7845:
        case scm::eOperation::NopCharVcs0504:
        case scm::eOperation::UnknownCharAudioCommand5171:
        case scm::eOperation::UnknownCharAudioCommand8157:
        case scm::eOperation::SetCharMoney:
        case scm::eOperation::IsCharModel:
        case scm::eOperation::SetCharAnsweringMobile:
        case scm::eOperation::SetCharIgnoreThreatsBehindObjects:
        case scm::eOperation::UnknownCharCheckCommand8517:
        case scm::eOperation::UnknownIsSpecifiedAreaForCharSetUp:
        case scm::eOperation::HasCharSpottedChar:
        case scm::eOperation::GetDeadCharPickupCoords:
        case scm::eOperation::GetDeadCharCoordinates:
        case scm::eOperation::CharWanderDir:
        case scm::eOperation::SetCharInPlayersGroupCanFight:
        case scm::eOperation::SetCharCrouchWhenThreatened:
        case scm::eOperation::SetCharCanBeDamagedByMembersOfGang:
        case scm::eOperation::SetCharCeaseAttackTimer:
        case scm::eOperation::DontRemoveChar:
        case scm::eOperation::UnknownCharCommand5618:
        case scm::eOperation::UnknownCharSetCommand3747:
        case scm::eOperation::IsCharStuck:
        case scm::eOperation::IsCharPedType:
        case scm::eOperation::ClearCharLeadership:
        case scm::eOperation::SetCharEvasiveDive:
        case scm::eOperation::SetCharDrownsInWater:
        case scm::eOperation::IsCharStopped:
            return ProcessPedCommands(t, d);
        case scm::eOperation::GetCarHeading:
        case scm::eOperation::GetCarSpeed:
        case scm::eOperation::IsCarDead:
        case scm::eOperation::IsCarDriverBeingJacked:
        case scm::eOperation::IsCarUpright:
        case scm::eOperation::IsCarInWater:
        case scm::eOperation::UnknownVehicleCommand532c:
        case scm::eOperation::UnknownCarDoorCommand2714:
        case scm::eOperation::CreateRopeForCar:
        case scm::eOperation::DeleteRopeFromCar:
        case scm::eOperation::UnknownGetObjectFromCarCommand8457:
        case scm::eOperation::UnknownGetCarFromCarCommand7457:
        case scm::eOperation::UnknownObjectSetCommand5758:
        case scm::eOperation::UnknownCarSetCommand5758:
        case scm::eOperation::UnknownGetObjectFromCarCommand7393:
        case scm::eOperation::UnknownCarSetCommand9338:
        case scm::eOperation::GetCarColours:
        case scm::eOperation::OverrideCarRemoteControl:
        case scm::eOperation::GiveRemoteControlledCarToPlayer:
        case scm::eOperation::IsPlayerInRemoteMode:
        case scm::eOperation::SetEnableRcDetonate:
        case scm::eOperation::SetEnableRcDetonateOnContact:
        case scm::eOperation::RemoveRcBuggy:
        case scm::eOperation::BlowUpRcBuggy:
        case scm::eOperation::SetCarIsReward:
        case scm::eOperation::CancelRemoteMode:
        case scm::eOperation::UnknownCommand5271:
        case scm::eOperation::FireHunterGun:
        case scm::eOperation::IsCarInAirProper:
        case scm::eOperation::GetDriverOfCar:
        case scm::eOperation::SetCarHeavy:
        case scm::eOperation::LockCarDoors:
        case scm::eOperation::ExplodeCar:
        case scm::eOperation::SetCarHealth:
        case scm::eOperation::GetCarHealth:
        case scm::eOperation::BoatStop:
        case scm::eOperation::BoatGotoCoords:
        case scm::eOperation::SetBoatCruiseSpeed:
        case scm::eOperation::AnchorBoat:
        case scm::eOperation::CarWanderRandomly:
        case scm::eOperation::StartCharFire:
        case scm::eOperation::SetAllOccupantsOfCarLeaveCar:
        case scm::eOperation::StartCarFire:
        case scm::eOperation::RemoveScriptFire:
        case scm::eOperation::IsCarOnFire:
        case scm::eOperation::SetCarCanBeDamaged:
        case scm::eOperation::SetCarOnlyDamagedByPlayer:
        case scm::eOperation::SetCarMaxHealth:
        case scm::eOperation::MarkCarAsNoLongerNeeded:
        case scm::eOperation::CreateCar:
        case scm::eOperation::DeleteCar:
        case scm::eOperation::CarSetIdle:
        case scm::eOperation::SetCarTempAction:
        case scm::eOperation::CarGotoCoordinatesAccurate:
        case scm::eOperation::CarGotoCoordinates:
        case scm::eOperation::SetCarCruiseSpeed:
        case scm::eOperation::SetCarForwardSpeed:
        case scm::eOperation::SetCarHeading:
        case scm::eOperation::TurnCarToFaceCoord:
        case scm::eOperation::CreateCharInsideCar:
        case scm::eOperation::GetOffsetFromCarInWorldCoords:
        case scm::eOperation::GetOffsetFromCharInWorldCoords:
        case scm::eOperation::SetTankDetonateCars:
        case scm::eOperation::SetCarRandomRouteSeed:
        case scm::eOperation::SetCarDrivingStyle:
        case scm::eOperation::HeliGotoCoords:
        case scm::eOperation::SetHeliOrientation:
        case scm::eOperation::ClearHeliOrientation:
        case scm::eOperation::SetHeliStabiliser:
        case scm::eOperation::UnknownHeliCommand7314:
        case scm::eOperation::SetCarAvoidLevelTransitions:
        case scm::eOperation::SetCarMission:
        case scm::eOperation::IsCarHealthGreater:
        case scm::eOperation::IsCarStuckOnRoof:
        case scm::eOperation::AddUpsidedownCarCheck:
        case scm::eOperation::GetNumberOfPassengers:
        case scm::eOperation::GetMaximumNumberOfPassengers:
        case scm::eOperation::IsCarUpsidedown:
        case scm::eOperation::ChangeCarColour:
        case scm::eOperation::IsCarOnScreen:
        case scm::eOperation::GetCarForwardX:
        case scm::eOperation::GetCarForwardY:
        case scm::eOperation::SetCarStatus:
        case scm::eOperation::UnknownCarSetCommand2872:
        case scm::eOperation::ApplyVisibleDamageToCar:
        case scm::eOperation::IsCarModel:
        case scm::eOperation::IsThisVehicleACar:
        case scm::eOperation::IsVehiclePerformingWheelie:
        case scm::eOperation::IsVehiclePerformingStoppie:
        case scm::eOperation::IsCarSirenOn:
        case scm::eOperation::SetAllTaxisHaveNitro:
        case scm::eOperation::IsCarStopped:
        case scm::eOperation::IsCarVisiblyDamaged:
        case scm::eOperation::SetTaxiLights:
        case scm::eOperation::SwitchCarSiren:
        case scm::eOperation::SetCarWatertight:
        case scm::eOperation::SetUpsidedownCarNotDamaged:
        case scm::eOperation::GetCarModel:
        case scm::eOperation::IsCarTyreBurst:
        case scm::eOperation::UnknownCharSetCommand9817:
        case scm::eOperation::SetCarStrong:
        case scm::eOperation::AddStuckCarCheck:
        case scm::eOperation::RemoveStuckCarCheck:
        case scm::eOperation::IsCarStuck:
        case scm::eOperation::SetCarTraction:
        case scm::eOperation::IsCarPassengerSeatFree:
        case scm::eOperation::SetCarStayInFastLane:
        case scm::eOperation::ClearCarLastWeaponDamage:
        case scm::eOperation::SetCarStraightLineDistance:
        case scm::eOperation::PopCarBoot:
        case scm::eOperation::CloseAllCarDoors:
        case scm::eOperation::SetCanBurstCarTyres:
        case scm::eOperation::ClearCarLastDamageEntity:
        case scm::eOperation::SetVehicleToFadeIn:
        case scm::eOperation::PopCarBonnet:
        case scm::eOperation::StartScriptFire:
        case scm::eOperation::IsScriptFireExtinguished:
        case scm::eOperation::RemoveAllScriptFires:
        case scm::eOperation::CreateCharAsPassenger:
        case scm::eOperation::HasCarBeenDamagedByWeapon:
        case scm::eOperation::GetCarMaxHealth:
        case scm::eOperation::SetCarInitialRotationVelocity:
        case scm::eOperation::SetCarInitialVelocity:
        case scm::eOperation::GiveCarAlarm:
        case scm::eOperation::GetRandomCarInAreaNoSave:
        case scm::eOperation::GetRandomCarOfTypeInAreaNoSave:
        case scm::eOperation::GetRandomAliveCarOfTypeInAreaNoSave:
        case scm::eOperation::StoreCarCollidedWithNoSave:
        case scm::eOperation::Car:
        case scm::eOperation::UnknownCarPathCoordCommand6291:
        case scm::eOperation::RemoveUpsidedownCarCheck:
        case scm::eOperation::GetCarRotation:
        case scm::eOperation::SetCarRotation:
        case scm::eOperation::ProcessCarOpenDoor:
        case scm::eOperation::PopCarBootUsingPhysics:
        case scm::eOperation::DamageCarBoot:
        case scm::eOperation::RemoveCarBoot:
        case scm::eOperation::DamageCar:
        case scm::eOperation::MakeVehicleInvisible:
        case scm::eOperation::RemoveCarFromMissionCleanupList:
        case scm::eOperation::SetCarVisible:
            return ProcessVehicleCommands(t, d);
        case scm::eOperation::SetTargetCarForMissionGarage:
        case scm::eOperation::CarInsideGarage:
        case scm::eOperation::HasImportGarageSlotBeenFilled:
        case scm::eOperation::GarageContainCar:
        case scm::eOperation::IsGarageOpen:
        case scm::eOperation::IsGarageClosed:
        case scm::eOperation::VcsLockGarage:
        case scm::eOperation::OpenGarage:
        case scm::eOperation::CloseGarage:
        case scm::eOperation::VcsSetGarage:
        case scm::eOperation::VcsChangeGarageType:
        case scm::eOperation::GarageResprayDone:
        case scm::eOperation::SetGarageDoorTypeToSwingOpen:
        case scm::eOperation::SetGarageMaxCarsTo:
            return m_Garages.ProcessCommand(t, d, m_Scripts.m_Log, IsLcs());
        case scm::eOperation::RotateObject:
        case scm::eOperation::GetRandomObjectInAreaNoSave:
        case scm::eOperation::SlideObjectRelative:
        case scm::eOperation::SlideObject:
        case scm::eOperation::UnknownObjectSetCommand7418:
        case scm::eOperation::SetObjectHealth:
        case scm::eOperation::IsObjectStillAlive:
        case scm::eOperation::HasObjectBeenDamaged:
        case scm::eOperation::UnknownObjectCommand8421:
        case scm::eOperation::VcsDontRemoveObject:
        case scm::eOperation::VcsCreateObject:
        case scm::eOperation::GetOffsetFromObjectInWorldCoords:
        case scm::eOperation::VcsCreateObjectNoOffset:
        case scm::eOperation::VcsDeleteObject:
        case scm::eOperation::GetObjectHeading:
        case scm::eOperation::IsObjectInWater:
        case scm::eOperation::IsObjectOnScreen:
        case scm::eOperation::VcsSetObjectHeading:
        case scm::eOperation::VcsDoesObjectExist:
        case scm::eOperation::SetObjectDynamic:
        case scm::eOperation::SetObjectInitialVelocity:
        case scm::eOperation::SetCarModelComponents:
        case scm::eOperation::AddToObjectVelocity:
        case scm::eOperation::SortOutObjectCollisionWithCar:
        case scm::eOperation::FreezeObjectPosition:
        case scm::eOperation::SetObjectProofs:
        case scm::eOperation::AttachObjectToCar:
        case scm::eOperation::PlaceObjectRelativeToCar:
        case scm::eOperation::DetachObjectFromChar:
        case scm::eOperation::DetachObjectFromCar:
        case scm::eOperation::MarkObjectAsNoLongerNeeded:
        case scm::eOperation::SetObjectInitialRotationVelocity:
        case scm::eOperation::SetObjectRotation:
        case scm::eOperation::SetObjectRotationDontUpdateFrame:
        case scm::eOperation::ClearAreaOfObjects:
        case scm::eOperation::AttachObjectToChar:
        case scm::eOperation::UnknownObjectCommand0167:
        case scm::eOperation::MakeObjectTargettable:
        case scm::eOperation::UnknownCommand4981:
        case scm::eOperation::UnknownCommand6282:
        case scm::eOperation::UnknownGetObjectCommand4814:
        case scm::eOperation::HasObjectCollidedWithCar:
        case scm::eOperation::ResetCarNumCollidedEntities:
        case scm::eOperation::SetVisibilityOfClosestObjectOfType:
        case scm::eOperation::SetObjectRecordsCollisions:
        case scm::eOperation::HasObjectCollidedWithAnything:
        case scm::eOperation::GetObjectRotation:
            return ProcessObjectCommands(t, d);
        case scm::eOperation::UnknownCameraCommand6e11:
        case scm::eOperation::UnknownCameraCommand7521:
        case scm::eOperation::ShakeCam:
        case scm::eOperation::GetDebugCameraPosition:
        case scm::eOperation::GetDebugCameraPointAt:
        case scm::eOperation::SetCameraZoom:
        case scm::eOperation::GetCameraVehicleZoomBase:
        case scm::eOperation::HasPhotographBeenTaken:
        case scm::eOperation::SetPhotographHasNotBeenTaken:
        case scm::eOperation::UnknownCommand7264:
        case scm::eOperation::CameraLookAtEntity:
        case scm::eOperation::SetCameraVehicleZoomBase:
        case scm::eOperation::VcsSetNearClip:
        case scm::eOperation::SetInterpolationParameters:
        case scm::eOperation::SetFixedCameraPosition:
        case scm::eOperation::PointCameraAtPoint:
            return ProcessCameraCommands(t, d);
        default:
            return m_Player.m_Activities.ProcessCommand(d) || ProcessLocateCommands(t, d);
        }
    }
} // namespace stories

namespace stories
{
    void CWorld::SetPlayerControl(int enabled, scm::CRunningScript& thread, const scm::tScriptCommand& command)
    {
        if (!m_Player.m_bSpawned)
            return;
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PLAYER_CONTROL, m_Player.m_nPlayer, enabled);
        m_nPlayerControlOwner = enabled ? 0 : thread.m_nOwnerId;
        m_bHandedOff = m_bControlReady && enabled == 1;
        if (m_bHandedOff)
        {
            m_bSkipPending = false;
            m_bPadWasDown = false;
        }
        m_Scripts.m_Log << "CONTROL " << enabled << " " << Describe(thread, command) << "\n";
        m_Scripts.m_Log << "PLAYER control requested=" << enabled << " observed="
                        << m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_PLAYER_CONTROL_ON, m_Player.m_nPlayer)
                        << "\n"
                        << std::flush;
    }
    bool CWorld::ProcessOperation(scm::CRunningScript& thread, const scm::tScriptCommand& command)
    {
        if (command.operation == scm::eOperation::GrabPhone)
        {
            const auto& args = command.args;
            Require(args.at(2).ptr, "Missing phone output");
            args[2].Set(GrabPhone(args[0].AsFloat(), args[1].AsFloat()));
            return true;
        }
        using enum scm::eOperation;
        const auto& a = command.args;
        switch (command.operation)
        {
        case DeathArrestState:
            thread.m_bDeathArrestEnabled = a.at(0).AsInt() == 1;
            return true;
        case DeclareMissionFlag:
        case DeclareFortStauntonFlag:
            if (!a[0].ptr || a[0].type < (IsVcs() ? 0xcd : 0xcc))
                return false;
            if (command.operation == DeclareMissionFlag)
                m_nMissionFlag = a[0].index;
            else
                m_pFortStauntonFlag = a[0].ptr;
            return true;
        case SwitchWorldProcessing:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SWITCH_WORLD_PROCESSING, a[0].AsInt());
            return true;
        case SetPlayerControl:
            this->SetPlayerControl(a.at(1).AsInt(), thread, command);
            return true;
        case RegisterMissionGiven:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REGISTER_MISSION_GIVEN);
            return true;
        case DeathArrestExecuted:
            thread.UpdateCompareFlag(thread.m_bDeathArrestExecuted, command.neg);
            return true;
        case LoadMissionText:
            m_CutsceneMgr.LoadMissionText(a[0].val.str);
            m_Scripts.m_Log << "MISSION_TEXT " << a[0].val.str << std::endl;
            return true;
        case RemovePlayerWeapons:
            if (!m_Player.m_bSpawned || a.at(0).AsInt() != m_Player.m_nPlayer)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_ALL_CHAR_WEAPONS, m_Player.m_nActor);
            return true;
        case WantedMultiplier:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_WANTED_MULTIPLIER, a.at(0).AsFloat());
            return true;
        case ClearHelp:
            m_CutsceneMgr.m_PermanentHelp.clear();
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_HELP);
            return true;
        case ClearPrints:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_PRINTS);
            return true;
        case SetExtraColours:
            if (unsigned(a.at(0).AsInt()) >= 24)
                return false;
            m_Weather.Palette(a[0].AsInt(), a[1].AsInt() != 0);
            if (!IsVcs())
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_EXTRA_COLOURS, a[0].AsInt(), a[1].AsInt());
            return true;
        case MinutesToTime:
        {
            // SLUS 0x2287A8 truncates both arguments and rolls past midnight only once.
            const int target = 60 * u8(a[0].AsInt()) + u8(a[1].AsInt());
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_TIME_OF_DAY, sa::tScriptOutput{0}, sa::tScriptOutput{1});
            const int now = 60 * m_ScriptEngine.GetResult() + m_ScriptEngine.GetResult(1);
            a[2].Set(target - now + (target < now ? 1440 : 0));
            return true;
        }
        case SetExtraLight:
        {
            // US 0x1E3390 normalises the extra-colour light independently
            // of the moving outdoor sun. The zero vector defaults to +X.
            const auto dir = CVector{a[0].AsFloat(), a[1].AsFloat(), a[2].AsFloat()};
            const float length = dir.GetLength();
            if (!std::isfinite(length))
                return false;
            m_Weather.m_ExtraLight = length > 0.f ? dir * (1.f / length) : CVector{1.f, 0.f, 0.f};
            return true;
        }
        case LoadScene:
        {
            auto p = CVector{a[0].AsFloat(), a[1].AsFloat(), a[2].AsFloat()};
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, p.x, p.y);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, p.x, p.y, p.z);
            return true;
        }
        case Widescreen:
            SetWidescreen(a.at(0).AsInt() != 0, thread.m_nOwnerId);
            return true;
        case LoadCutscene:
            m_CutsceneMgr.LoadCutsceneData(a.at(0).val.str);
            return true;
        case HasCutsceneLoaded:
            thread.UpdateCompareFlag(m_CutsceneMgr.m_bLoaded, command.neg);
            return true;
        case StartCutscene:
            m_CutsceneMgr.StartCutscene(m_CutsceneMgr.m_nPreviewOffset);
            return true;
        case CutsceneTime:
            a.at(0).Set(i32(m_CutsceneMgr.m_Sample * 1000. / CCutsceneClock::SamplesPerSecond));
            return true;
        case HasCutsceneFinished:
            thread.UpdateCompareFlag(m_CutsceneMgr.HasCutsceneFinished(), command.neg);
            return true;
        case ClearCutscene:
            m_CutsceneMgr.DeleteCutsceneData();
            if (IsLcs())
            {
                // DeleteCutsceneData restores the gameplay camera and releases
                // MakePlayerSafe (SLUS-21423 0x357B24..0x357BAC). A subsequent
                // SET_CAMERA_BEHIND_PLAYER only changes the camera direction.
                m_Camera.CancelPan();
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                SetWidescreen(false, 0);
                this->SetPlayerControl(1, thread, command);
            }
            return true;
        case scm::eOperation::GetRandomCopInArea:
        case scm::eOperation::GetRandomCharInArea:
            return this->GetRandomCharInArea(thread, command);
        case TurnPhoneOn:
        case TurnPhoneOff:
        {
            const int index = a.at(0).AsInt();
            Require(unsigned(index) < m_nAllocatedPhones, "Invalid LCS phone");
            // A ringing booth can have a locate cylinder without an SCM radar trace.
            // Keep the proximity icon separate from script handles and objectives.
            auto& phone = m_Phones[index];
            if (command.operation == TurnPhoneOff)
            {
                if (phone.blip != -1)
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_BLIP, std::exchange(phone.blip, -1));
                return true;
            }
            if (phone.blip != -1)
                return true;
            const auto icon = std::ranges::find(m_Radar.m_Icons, "phone", &CRadar::tIcon::name);
            if (icon != m_Radar.m_Icons.end() && icon->texture && icon->slot)
            {
                const auto& p = phone.position;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_COORD, p.x, p.y, p.z,
                                              icon->slot, sa::tScriptOutput{0});
                phone.blip = m_ScriptEngine.GetResult();
            }
            return true;
        }
        case HospitalRestart:
        case PoliceRestart:
        {
            const float x = a.at(0).AsFloat(), y = a[1].AsFloat();
            float z = a[2].AsFloat();
            if (z <= -100.f)
                z = reinterpret_cast<float(__cdecl*)(float, float)>(sa::addr::FindGroundZForCoord)(x, y);
            m_ScriptEngine.ExecuteCommand(command.operation == HospitalRestart ? sa::COMMAND_ADD_HOSPITAL_RESTART
                                                                               : sa::COMMAND_ADD_POLICE_RESTART,
                                          x, y, z, a[3].AsFloat(), 0);
            return true;
        }
        case SetCameraBehindPlayer:
        case RestoreCamera:
        case RestoreCameraJumpcut:
        case SetOnscreenCounterDisplayMoneyValue:
        case ActivateSaveMenu:
        case HasSaveGameFinished:
            return ProcessWorldCommands(thread, command);
        case AnyCarCheats:
            thread.UpdateCompareFlag(m_ScriptEngine.ExecuteCommand(sa::COMMAND_ARE_ANY_CAR_CHEATS_ACTIVATED),
                                     command.neg);
            return true;
        case IsPlayerMadeSafe:
            thread.UpdateCompareFlag((*reinterpret_cast<const uint16_t*>(sa::addr::ControlsDisabled) & 0x20) != 0,
                                     command.neg);
            return true;
        case GetControllerMode:
            a.at(0).Set(int(*reinterpret_cast<const int16_t*>(sa::addr::ControllerMode)));
            return true;
        case GameTimer:
            a.at(0).Set(i32(m_Scripts.m_VM.m_nClock));
            return true;
        case RandomIntInRange:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GENERATE_RANDOM_INT_IN_RANGE, a[0].AsInt(), a[1].AsInt(),
                                          sa::tScriptOutput{0});
            a.at(2).Set(m_ScriptEngine.GetResult());
            return true;
        case KillFrenzyStatus:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_READ_KILL_FRENZY_STATUS, sa::tScriptOutput{0});
            a.at(0).Set(m_ScriptEngine.GetResult());
            return true;
        case GetRandomCarInArea:
            return ProcessVehicleCommand(thread, command);
        case SetTotalRampages:
            m_nTotalRampages = a.at(0).AsInt();
            return true;
        case SetTotalExports:
            m_nTotalExports = a.at(0).AsInt();
            return true;
        case HasPickupBeenCollected:
        {
            ObservePickupRewards();
            const int handle = a.at(0).AsInt();
            // LCS queries the collection history by value, even for a zero
            // reference. The live ownership registry is only for cleanup.
            const bool collected = m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_PICKUP_BEEN_COLLECTED, handle);
            if (collected && m_SavePickups.erase(handle))
                m_Pickups.Remove(handle);
            thread.UpdateCompareFlag(collected, command.neg);
            return true;
        }
        case RemovePickup:
        {
            const int handle = a.at(0).AsInt();
            m_SavePickups.erase(handle);
            if (m_Pickups.Remove(handle))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_PICKUP, handle);
            return true;
        }
        case SetFadingColour:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_FADING_COLOUR, a[0].AsInt(), a[1].AsInt(), a[2].AsInt());
            return true;
        case SetNearClip:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_NEAR_CLIP, a[0].AsFloat());
            return true;
        case ForceWeatherNow:
        {
            // Map sunny, cloudy, rainy, foggy and extra sunny to the corresponding SA presets.
            constexpr std::array weather{1, 4, 8, 9, 0};
            if (unsigned(a.at(0).AsInt()) >= weather.size())
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_FORCE_WEATHER_NOW, weather[a[0].AsInt()]);
            return true;
        }
        case BuildWorldGeometry:
            // This is a query for a developer geometry build, not a request to load a scene.
            // The retail installation streams prebuilt IPLs and has no in-game geometry builder.
            Require(m_Buildings.HasPhysicalBuildings(), "Missing LCS world geometry");
            thread.UpdateCompareFlag(m_Scripts.m_VM.m_Image.Profile().build != eStoryBuild::Retail, command.neg);
            return true;
        case IsCollisionInMemory:
            thread.UpdateCompareFlag(m_Zones.Level() == a.at(0).AsInt(), command.neg);
            return true;
        case SetGangPeds:
        case SetGangCar:
        case SetGangWeapons:
        case ZonePeds:
        case ZoneCars:
        case ZoneGroup:
        case ZoneCivilianCars:
            m_Zones.ProcessCommand(command, m_Scripts.m_Log);
            return true;
        case RoadsOn:
        case RoadsOff:
        case PedRoadsOn:
        case PedRoadsOff:
        case PedRoadsOffAngled:
        case MarkRoadsBetweenLevels:
        {
            const auto op = command.operation;
            const bool ped = op == PedRoadsOn || op == PedRoadsOff || op == PedRoadsOffAngled;
            const bool off = op == RoadsOff || op == PedRoadsOff || op == PedRoadsOffAngled;
            const float width = op == PedRoadsOffAngled ? a.at(6).AsFloat() : 0.f;
            Require(op != PedRoadsOffAngled || width > 0, "Invalid LCS angled road width");
            const auto count = m_PathFind.SwitchRoads({a[0].AsFloat(), a[1].AsFloat(), a[2].AsFloat()},
                                                      {a[3].AsFloat(), a[4].AsFloat(), a[5].AsFloat()}, ped, off,
                                                      op == MarkRoadsBetweenLevels, width);
            m_Population.m_Traffic.SyncClosures(m_PathFind, false);
            m_Scripts.m_Log << "PATHS changed=" << count << " pedestrians=" << ped << "\n";
            return true;
        }
        case EnableFerryPath:
            m_Ferry.EnableFerryPath(a[0].AsInt(), *this);
            return true;
        case DisableFerryPath:
            m_Ferry.DisableFerryPath(a[0].AsInt(), *this);
            return true;
        case GetClosestDockedFerry:
            a[2].Set(m_Ferry.Closest({a[0].AsFloat(), a[1].AsFloat(), 0}));
            return true;
        case OpenFerryDoor:
        case CloseFerryDoor:
            m_Ferry.SetDoor(a[0].AsInt(), command.operation == OpenFerryDoor, GetPosition(m_Player.m_nActor));
            return true;
        case IsFerryDoorOpen:
        case IsFerryDoorClosed:
        {
            const auto& boat = m_Ferry.m_Boats.at(a[0].AsInt());
            const bool open = command.operation == IsFerryDoorOpen;
            thread.UpdateCompareFlag(m_Ferry.m_bEnabled && boat.opening == open && boat.door == float(open),
                                     command.neg);
            return true;
        }
        case SkipFerryToNextDock:
            m_Ferry.Skip(a[0].AsInt());
            return true;
        case GetFerryBoardingSpace:
        {
            const auto p = m_Ferry.BoardingSpace(a[0].AsInt(), a[1].AsInt(), a[2].AsInt(), a[3].AsInt());
            a[4].Set(scm::SCRIPT_VAR::FromFloat(p.x));
            a[5].Set(scm::SCRIPT_VAR::FromFloat(p.y));
            return true;
        }
        case GetFerryHeading:
        {
            const auto forward = m_Ferry.m_Boats.at(a[0].AsInt()).pose.forward;
            a[1].Set(scm::SCRIPT_VAR::FromFloat(std::atan2(-forward.x, forward.y)));
            return true;
        }
        case SetFerriesDisabled:
            m_Ferry.m_bDisabled = a[1].AsInt() != 0;
            return true;
        case CompleteFerryDoorMovement:
            m_Ferry.FinishDoor(a[0].AsInt());
            return true;
        case SwitchFerryCollision:
            m_Ferry.m_bDeck = a[0].AsInt() == 1;
            return true;
        case SetBridgeState:
            m_PathFind.SetBridgeState(a[0].AsInt());
            m_Population.m_Traffic.SyncClosures(m_PathFind, false);
            return true;
        case SetTime:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, a[0].AsInt(), a[1].AsInt());
            return true;
        case ClearExtraColours:
            m_Weather.Palette(-1, a.at(0).AsInt() != 0);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_EXTRA_COLOURS, a[0].AsInt());
            return true;
        case SetCarDensity:
            m_Population.m_fCarDensity = a[0].AsFloat();
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_DENSITY_MULTIPLIER, a[0].AsFloat());
            return true;
        case SetAreaVisible:
            SetVisibleArea(a[0].AsInt());
            return true;
        case FreezePedZoom:
            m_nFrozenPedZoom = a[0].AsInt() ? *reinterpret_cast<int*>(sa::addr::PedZoom) : -1;
            return true;
        case GetCameraPedZoom:
        case CameraPedZoom:
        {
            const int index = *reinterpret_cast<const u8*>(sa::addr::ActiveCam);
            if (index >= 3)
                return false;
            auto mode = *reinterpret_cast<const uint16_t*>(sa::addr::CameraMode + index * sa::addr::CamSize);
            if (command.operation == GetCameraPedZoom)
            {
                Require(a[0].ptr, "Missing LCS zoom output");
                a[0].Set(mode == 4 ? *reinterpret_cast<int*>(sa::addr::PedZoom) : -1);
            }
            else if (mode == 4 && a[0].AsInt() != -1)
            {
                Require(a[0].AsInt() >= 0 && a[0].AsInt() <= 3, "LCS ped zoom out of range");
                *reinterpret_cast<int*>(sa::addr::PedZoom) = a[0].AsInt();
                if (m_nFrozenPedZoom >= 0)
                    m_nFrozenPedZoom = a[0].AsInt();
            }
            return true;
        }
        case SetHiddenPackagesCollected:
            m_nHiddenPackages = a.at(0).AsInt();
            return true;
        case SetUniqueJumpsTotal:
            m_nJumpsTotal = a.at(0).AsInt();
            return true;
        case SetUniqueJumpsFound:
            m_nJumpsFound = a.at(0).AsInt();
            return true;
        case AddMoneySpentOnWeapons:
        {
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_FLOAT_STAT, sa::addr::StatWeaponBudget,
                                          sa::tScriptOutput{0});
            const float spent = m_ScriptEngine.GetFloatResult(0) + float(a.at(0).AsInt());
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_FLOAT_STAT, sa::addr::StatWeaponBudget, spent);
            return true;
        }
        case ProgressPercentage:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_PROGRESS_PERCENTAGE, sa::tScriptOutput{0});
            a.at(0).Set(m_ScriptEngine.GetResult());
            return true;
        case CreatePickup:
        case CreatePickupWithAmmo:
            return ProcessPickupCommand(thread, command);
        case CreateCarGenerator:
        case SwitchCarGenerator:
            return ProcessGeneratorCommand(command);
        case SetGenerateCarsAroundCamera:
            *reinterpret_cast<bool*>(sa::addr::CarsGeneratedAroundCamera) = a[0].AsInt() != 0;
            return true;
        case SetCarTiltedByChar:
        {
            const int vehicle = a[0].AsInt(), actor = a[1].AsInt();
            if (!IsVehicleValid(vehicle) || !IsPedValid(actor))
                return false;
            auto car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(vehicle);
            auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(actor);
            if (!car || !ped)
                return false;
            auto point = GetPosition(actor) - GetPosition(vehicle, true);
            point.z = 0.f;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GENERATE_RANDOM_FLOAT_IN_RANGE, -1.2f, -.8f,
                                          sa::tScriptOutput{0});
            const float impulse =
                m_ScriptEngine.GetFloatResult(0) * *reinterpret_cast<float*>(ped + sa::addr::PhysicalMass);
            reinterpret_cast<void(__thiscall*)(void*, CVector, CVector)>(sa::addr::ApplyTurnForce)(
                car, {0.f, 0.f, impulse}, point);
            return true;
        }
        case StreamBuildingSwaps:
        case IsWorldStreamingComplete:
            thread.UpdateCompareFlag(m_Buildings.StreamSwaps(*this, command.operation == StreamBuildingSwaps),
                                     command.neg);
            return true;
        case SwapToStreamedSector:
            m_Buildings.CommitSwaps(*this);
            return true;
        case IsCarCrushed:
        case IsCraneLiftingCar:
        {
            const bool crushed = command.operation == IsCarCrushed;
            const int car = a[crushed ? 0 : 2].AsInt();
            const bool match =
                car > 0 && std::any_of(m_Cranes.begin(), m_Cranes.end(),
                                       [&](const auto& crane)
                                       {
                                           if (crushed)
                                               return crane.crushed == car;
                                           return crane.vehicle == car && crane.elapsed < 6000 &&
                                                  IsVehicleValid(car) &&
                                                  std::hypot(a[0].AsFloat() - crane.position.x,
                                                             a[1].AsFloat() - crane.position.y) < 100.f;
                                       });
            thread.UpdateCompareFlag(match, command.neg);
            return true;
        }
        case SetCrusherRewardMultiplier:
            m_nCrusherRewardMultiplier = u8(a[0].AsInt());
            return true;
        case ActivateCrusherCrane:
            ActivateCrusher(command);
            return true;
        case SetClosestObjectVisibility:
        case SwapNearestBuilding:
        case scm::eOperation::SwapBuildings:
            return m_Buildings.ProcessCommand(command, m_Scripts);
        case SetGarage:
        case RotatingGarageDoor:
        case DisableGarageCamera:
        case GarageCapacity:
        case ChangeGarageType:
        case LockGarage:
            return m_Garages.ProcessCommand(thread, command, m_Scripts.m_Log);
        default:
            return ProcessObjectCommand(thread, command) || ProcessPlayerCommand(thread, command) ||
                   m_CutsceneMgr.ProcessCutsceneCommands(thread, command);
        }
    }
} // namespace stories
