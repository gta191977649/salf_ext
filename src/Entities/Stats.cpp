#include "Entities/Stats.h"
#include "Scripts/Script.h"

namespace stories
{
    tActivityStats::tActivityStats()
    {
        positions.fill(INT32_MAX);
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
        switch (command.operation)
        {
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
