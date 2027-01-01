#include "Entities/Stats.h"
#include "Scripts/Script.h"

namespace stories
{
    tActivityStats::tActivityStats()
    {
        positions.fill(INT32_MAX);
        liberty.banditPositions.fill(INT32_MAX);
        liberty.streetPositions.fill(INT32_MAX);
    }

    bool tActivityStats::ProcessCommand(const scm::tScriptCommand& command)
    {
        using enum scm::eOperation;
        const auto& args = command.args;
        const auto first = args.empty() ? 0 : args.front().AsInt();
        auto count = [&](uint32_t& total)
        {
            if (!args.empty())
                return false;
            ++total;
            return true;
        };
        auto highest = [&](int& record)
        {
            if (args.size() != 1)
                return false;
            record = std::max(record, first);
            return true;
        };
        auto fastest = [&](int& record)
        {
            if (args.size() != 1)
                return false;
            record = std::min(record, first);
            return true;
        };
        auto hoop = [&](float& record)
        {
            if (args.size() != 1)
                return false;
            // EE CVT.W.S discards the fractional part before scaling back to tenths.
            const auto scaled = args[0].AsFloat() * 10.f;
            if (!std::isfinite(scaled))
                return false;
            record = std::max(record, std::trunc(scaled) * .1f);
            return true;
        };
        // The indexed handlers at 0x28A2C0..0x28A4EC select the course first.
        // They accept the next time unconditionally when the stored value is zero.
        auto updateTime = [](int& record, int value)
        {
            if (!record || value < record)
                record = value;
        };
        auto course = [&](auto& courses, int tCourseTimes::* field)
        {
            if (args.size() != 2 || first < 0 || size_t(first) >= courses.size())
                return false;
            updateTime(courses[first].*field, args[1].AsInt());
            return true;
        };
        auto add = [&](auto& total)
        {
            if (args.size() != 1)
                return false;
            total += first;
            return true;
        };
        auto score = [&](float& record)
        {
            if (args.size() != 1)
                return false;
            record = std::max(record, float(first));
            return true;
        };
        auto position = [&](auto& records)
        {
            if (args.size() != 2 || size_t(first) >= records.size())
                return false;
            records[first] = std::min(records[first], args[1].AsInt());
            return true;
        };
        switch (command.operation)
        {
        case RegisterCarSold:
            return count(liberty.cars);
        case RegisterBikeSold:
            return count(liberty.bikes);
        case AddMoneyMadeWithCarSales:
            return add(liberty.carMoney);
        case AddMoneyMadeWithBikeSales:
            return add(liberty.bikeMoney);
        case AddMoneyMadeCollectingTrash:
            return add(liberty.trashMoney);
        case RegisterGuardianAngelMissionPassed:
            return count(liberty.guardianPasses);
        case RegisterHighestGuardianAngelJusticeDished:
            // SLUS-21423 0x2F1C40 calls 0x231B88, which increments once regardless of a0.
            if (args.size() != 1)
                return false;
            ++liberty.justice;
            return true;
        case RegisterGuardianAngelLevel:
            if (args.size() != liberty.guardian.size())
                return false;
            for (size_t i = 0; i < args.size(); ++i)
                liberty.guardian[i] = std::max(liberty.guardian[i], args[i].AsInt());
            return true;
        case RegisterMaxKillsOnRcTriad:
            return highest(liberty.triad);
        case RegisterHighestLevelSlashTv:
            return highest(liberty.slashLevel);
        case AddMoneyMadeWithSlashTv:
            return add(liberty.slashMoney);
        case AddTotalKillsOnSlashTv:
            return add(liberty.slashKills);
        case AddPizzasDelivered:
            return add(liberty.pizzas);
        case AddNoodlesDelivered:
            return add(liberty.noodles);
        case AddMoneyMadeFromTourist:
            return add(liberty.tourMoney);
        case AddTouristsTakenToSpots:
            return add(liberty.tourists);
        case RegisterScrapyardChallengeScore:
            return score(liberty.scrapyard);
        case Register9MmMayhemScore:
            return score(liberty.mayhem);
        case RegisterScooterShooterScore:
            return score(liberty.scooter);
        case RegisterWichitaWipeoutScore:
            return score(liberty.wichita);
        case RegisterDirtBikeAirTime:
            return highest(liberty.air);
        case RegisterMostTimeLeftTrainRace:
            return highest(liberty.trainLeft);
        case RegisterBestTimeGogoFaggio:
            if (args.size() != 1)
                return false;
            updateTime(liberty.faggio, first);
            return true;
        case RegisterBestBanditLapTime:
            if (args.size() != 2 || size_t(first) >= liberty.banditLaps.size())
                return false;
            updateTime(liberty.banditLaps[first], args[1].AsInt());
            return true;
        case RegisterBestBanditPosition:
            return position(liberty.banditPositions);
        case RegisterStreetRaceBestPosition:
            return position(liberty.streetPositions);
        case RegisterStreetRaceFastestTime:
            return course(liberty.street, &tCourseTimes::time);
        case RegisterStreetRaceFastestLap:
            return course(liberty.street, &tCourseTimes::lap);
        case RegisterDirtBikeFastestTime:
            return course(liberty.dirt, &tCourseTimes::time);
        case RegisterDirtBikeFastestLap:
            return course(liberty.dirt, &tCourseTimes::lap);
        case RegisterLifeSaved:
            return count(livesSaved);
        case RegisterCriminalCaught:
            return count(criminalsCaught);
        case RegisterFireExtinguished:
            return count(firesExtinguished);
        case RegisterEmpireJobCompleted:
            if (args.size() != 1 || first < 1 || size_t(first) > empireJobs.size())
                return false;
            ++empireJobs[first - 1];
            return true;
        case RegisterAmbulanceLevel:
            return highest(ambulance);
        case SaveHighestVigilanteLevel:
            return highest(vigilante);
        case RegisterFireLevel:
            return highest(fire);
        case RegisterAirAmbulanceLevel:
            return highest(airAmbulance);
        case RegisterViceSightsLevel:
            return highest(viceSights);
        case RegisterFireCopterLevel:
            return highest(fireCopter);
        case RegisterBeachPatrolLevel:
            return highest(beachPatrol);
        case RegisterLongestFacePlantDistance:
            if (args.size() != 1 || !std::isfinite(args[0].AsFloat()))
                return false;
            facePlant = std::max(facePlant, args[0].AsFloat());
            return true;
        case RegisterDrivingRangeStat:
            if (args.size() != 2 || !std::isfinite(args[1].AsFloat()))
                return false;
            drivingRangeScore = std::max(drivingRangeScore, first);
            drivingRangeDistance = std::max(drivingRangeDistance, args[1].AsFloat());
            return true;
        case RegisterMostDamageCausedOnCrashMission:
            return highest(crashDamage);
        case RegisterRushDamageValue:
            return highest(rushDamage);
        case RegisterShrangeScore:
            return highest(rangeScore);
        case RegisterShrangeAccuracy:
            return highest(rangeAccuracy);
        case RegisterShrangeTime:
            return fastest(shootingRange);
        case RegisterFastestTimeOnMashingUpTheMall:
            return fastest(mall);
        case RegisterFastestTimeOnHarborHoverRace:
            return fastest(harborHover);
        case RegisterFastestTimeOnHaitiHoverRace:
            return fastest(haitiHover);
        case RegisterCrimsOnWingsTime:
            return fastest(crimsOnWings);
        case RegisterPcjplayTownTime:
            return fastest(pcjTown);
        case RegisterPcjplayPointTime:
            return fastest(pcjPoint);
        case RegisterDockPcjplayTime:
            return fastest(pcjDock);
        case RegisterParkPcjplayTime:
            return fastest(pcjPark);
        case RegisterMvraceTime:
            return fastest(mvRace);
        case RegisterMvrace2Time:
            return fastest(mvRace2);
        case RegisterSkywolfTime:
            return fastest(skywolf);
        case RegisterAirrace2Time:
            return fastest(airRace2);
        case RegisterDtrialFurthestHoop:
            return hoop(dHoop);
        case RegisterBtrialFurthestHoop:
            return hoop(bHoop);
        case RegisterQttrialFurthestHoop:
            return hoop(qtHoop);
        case RegisterGtrialFurthestHoop:
            return hoop(gHoop);
        case RegisterWatersportsTime:
            return course(watersports, &tCourseTimes::time);
        case RegisterWatersportsBestLap:
            return course(watersports, &tCourseTimes::lap);
        case RegisterDtrialTime:
            return course(dTrial, &tCourseTimes::time);
        case RegisterDtrialBestLap:
            return course(dTrial, &tCourseTimes::lap);
        case RegisterBtrialTime:
            return course(bTrial, &tCourseTimes::time);
        case RegisterBtrialBestLap:
            return course(bTrial, &tCourseTimes::lap);
        case RegisterQttrialTime:
            return course(qtTrial, &tCourseTimes::time);
        case RegisterQttrialBestLap:
            return course(qtTrial, &tCourseTimes::lap);
        case RegisterTurismoTime:
            return course(turismo, &tCourseTimes::time);
        case RegisterTurismoBestLap:
            return course(turismo, &tCourseTimes::lap);
        case RegisterTurismoBestPosition:
            if (args.size() != 2 || first < 0 || size_t(first) >= positions.size())
                return false;
            positions[first] = std::min(positions[first], args[1].AsInt());
            return true;
        case RegisterGtrialTime:
        case RegisterGtrialBestLap:
            if (args.size() != 1)
                return false;
            updateTime(command.operation == RegisterGtrialTime ? gTrial.time : gTrial.lap, first);
            return true;
        default:
            return false;
        }
    }
} // namespace stories
