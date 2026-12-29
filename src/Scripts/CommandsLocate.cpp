#include "World/World.h"

namespace stories
{
    namespace
    {
        enum class eLocation : u8
        {
            Char,
            Car,
            Object,
            Point,
            Area
        };
        struct tLocationCommand
        {
            scm::eOperation operation;
            sa::eScriptCommands native;
            eLocation subject, target;
        };

        // VCS and SA use different instruction numbers, including gaps in each family.
        using enum eLocation;
        constexpr tLocationCommand Commands[] = {
            {scm::eOperation::IsCharInArea2d, sa::COMMAND_IS_CHAR_IN_AREA_2D, Char, Area},
            {scm::eOperation::IsCharInArea3d, sa::COMMAND_IS_CHAR_IN_AREA_3D, Char, Area},
            {scm::eOperation::IsCarInArea2d, sa::COMMAND_IS_CAR_IN_AREA_2D, Car, Area},
            {scm::eOperation::IsCarInArea3d, sa::COMMAND_IS_CAR_IN_AREA_3D, Car, Area},
            {scm::eOperation::LocateCharAnyMeans2d, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_2D, Char, Point},
            {scm::eOperation::LocateCharOnFoot2d, sa::COMMAND_LOCATE_CHAR_ON_FOOT_2D, Char, Point},
            {scm::eOperation::LocateCharInCar2d, sa::COMMAND_LOCATE_CHAR_IN_CAR_2D, Char, Point},
            {scm::eOperation::LocateStoppedCharAnyMeans2d, sa::COMMAND_LOCATE_STOPPED_CHAR_ANY_MEANS_2D, Char,
             Point},
            {scm::eOperation::LocateStoppedCharOnFoot2d, sa::COMMAND_LOCATE_STOPPED_CHAR_ON_FOOT_2D, Char, Point},
            {scm::eOperation::LocateStoppedCharInCar2d, sa::COMMAND_LOCATE_STOPPED_CHAR_IN_CAR_2D, Char, Point},
            {scm::eOperation::LocateCharAnyMeansChar2d, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_CHAR_2D, Char, Char},
            {scm::eOperation::LocateCharOnFootChar2d, sa::COMMAND_LOCATE_CHAR_ON_FOOT_CHAR_2D, Char, Char},
            {scm::eOperation::LocateCharInCarChar2d, sa::COMMAND_LOCATE_CHAR_IN_CAR_CHAR_2D, Char, Char},
            {scm::eOperation::LocateCharAnyMeans3d, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_3D, Char, Point},
            {scm::eOperation::LocateCharOnFoot3d, sa::COMMAND_LOCATE_CHAR_ON_FOOT_3D, Char, Point},
            {scm::eOperation::LocateCharInCar3d, sa::COMMAND_LOCATE_CHAR_IN_CAR_3D, Char, Point},
            {scm::eOperation::LocateStoppedCharAnyMeans3d, sa::COMMAND_LOCATE_STOPPED_CHAR_ANY_MEANS_3D, Char,
             Point},
            {scm::eOperation::LocateStoppedCharOnFoot3d, sa::COMMAND_LOCATE_STOPPED_CHAR_ON_FOOT_3D, Char, Point},
            {scm::eOperation::LocateStoppedCharInCar3d, sa::COMMAND_LOCATE_STOPPED_CHAR_IN_CAR_3D, Char, Point},
            {scm::eOperation::LocateCharAnyMeansChar3d, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_CHAR_3D, Char, Char},
            {scm::eOperation::LocateCharOnFootChar3d, sa::COMMAND_LOCATE_CHAR_ON_FOOT_CHAR_3D, Char, Char},
            {scm::eOperation::LocateCharInCarChar3d, sa::COMMAND_LOCATE_CHAR_IN_CAR_CHAR_3D, Char, Char},
            {scm::eOperation::IsCharInAreaOnFoot2d, sa::COMMAND_IS_CHAR_IN_AREA_ON_FOOT_2D, Char, Area},
            {scm::eOperation::IsCharInAreaInCar2d, sa::COMMAND_IS_CHAR_IN_AREA_IN_CAR_2D, Char, Area},
            {scm::eOperation::IsCharStoppedInArea2d, sa::COMMAND_IS_CHAR_STOPPED_IN_AREA_2D, Char, Area},
            {scm::eOperation::IsCharStoppedInAreaOnFoot2d, sa::COMMAND_IS_CHAR_STOPPED_IN_AREA_ON_FOOT_2D, Char,
             Area},
            {scm::eOperation::IsCharStoppedInAreaInCar2d, sa::COMMAND_IS_CHAR_STOPPED_IN_AREA_IN_CAR_2D, Char,
             Area},
            {scm::eOperation::IsCharInAreaOnFoot3d, sa::COMMAND_IS_CHAR_IN_AREA_ON_FOOT_3D, Char, Area},
            {scm::eOperation::IsCharInAreaInCar3d, sa::COMMAND_IS_CHAR_IN_AREA_IN_CAR_3D, Char, Area},
            {scm::eOperation::IsCharStoppedInArea3d, sa::COMMAND_IS_CHAR_STOPPED_IN_AREA_3D, Char, Area},
            {scm::eOperation::IsCharStoppedInAreaOnFoot3d, sa::COMMAND_IS_CHAR_STOPPED_IN_AREA_ON_FOOT_3D, Char,
             Area},
            {scm::eOperation::IsCharStoppedInAreaInCar3d, sa::COMMAND_IS_CHAR_STOPPED_IN_AREA_IN_CAR_3D, Char,
             Area},
            {scm::eOperation::IsCarStoppedInArea2d, sa::COMMAND_IS_CAR_STOPPED_IN_AREA_2D, Car, Area},
            {scm::eOperation::IsCarStoppedInArea3d, sa::COMMAND_IS_CAR_STOPPED_IN_AREA_3D, Car, Area},
            {scm::eOperation::LocateCar2d, sa::COMMAND_LOCATE_CAR_2D, Car, Point},
            {scm::eOperation::LocateStoppedCar2d, sa::COMMAND_LOCATE_STOPPED_CAR_2D, Car, Point},
            {scm::eOperation::LocateCar3d, sa::COMMAND_LOCATE_CAR_3D, Car, Point},
            {scm::eOperation::LocateStoppedCar3d, sa::COMMAND_LOCATE_STOPPED_CAR_3D, Car, Point},
            {scm::eOperation::LocateCharAnyMeansCar2d, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_CAR_2D, Char, Car},
            {scm::eOperation::LocateCharOnFootCar2d, sa::COMMAND_LOCATE_CHAR_ON_FOOT_CAR_2D, Char, Car},
            {scm::eOperation::LocateCharInCarCar2d, sa::COMMAND_LOCATE_CHAR_IN_CAR_CAR_2D, Char, Car},
            {scm::eOperation::LocateCharAnyMeansCar3d, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_CAR_3D, Char, Car},
            {scm::eOperation::LocateCharOnFootCar3d, sa::COMMAND_LOCATE_CHAR_ON_FOOT_CAR_3D, Char, Car},
            {scm::eOperation::LocateCharInCarCar3d, sa::COMMAND_LOCATE_CHAR_IN_CAR_CAR_3D, Char, Car},
            {scm::eOperation::LocateCharAnyMeansObject2d, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_OBJECT_2D, Char,
             Object},
            {scm::eOperation::LocateCharOnFootObject2d, sa::COMMAND_LOCATE_CHAR_ON_FOOT_OBJECT_2D, Char, Object},
            {scm::eOperation::LocateCharInCarObject2d, sa::COMMAND_LOCATE_CHAR_IN_CAR_OBJECT_2D, Char, Object},
            {scm::eOperation::LocateCharAnyMeansObject3d, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_OBJECT_3D, Char,
             Object},
            {scm::eOperation::LocateCharOnFootObject3d, sa::COMMAND_LOCATE_CHAR_ON_FOOT_OBJECT_3D, Char, Object},
            {scm::eOperation::LocateCharInCarObject3d, sa::COMMAND_LOCATE_CHAR_IN_CAR_OBJECT_3D, Char, Object},
            {scm::eOperation::LocateObject2d, sa::COMMAND_LOCATE_OBJECT_2D, Object, Point},
            {scm::eOperation::LocateObject3d, sa::COMMAND_LOCATE_OBJECT_3D, Object, Point},
            {scm::eOperation::IsObjectInArea2d, sa::COMMAND_IS_OBJECT_IN_AREA_2D, Object, Area},
            {scm::eOperation::IsObjectInArea3d, sa::COMMAND_IS_OBJECT_IN_AREA_3D, Object, Area},
        };

        constexpr auto Lookup = []
        {
            std::array<const tLocationCommand*, size_t(scm::eOperation::Count)> table{};
            for (auto& command : Commands)
                table[size_t(command.operation)] = &command;
            return table;
        }();
    } // namespace

    bool CWorld::ProcessLocateCommands(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        const auto* command = size_t(d.operation) < Lookup.size() ? Lookup[size_t(d.operation)] : nullptr;
        if (!command)
            return false;
        const auto& a = d.args;
        auto valid = [&](eLocation subject, int handle)
        {
            switch (subject)
            {
            case Char:
                return IsPedValid(handle);
            case Car:
                return IsVehicleValid(handle);
            case Object:
                return IsObjectValid(handle);
            default:
                return false;
            }
        };
        const int h = a[0].AsInt();
        if (!valid(command->subject, h))
            return false;

        // SA evaluates the original volume, movement and vehicle requirements.
        // Its highlight flag draws a shadow. Queue the requested cylinder separately.
        const bool highlight = a.back().AsInt() != 0;
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        bool inside;
        if (command->target == Point || command->target == Area)
        {
            const bool spatial = a.size() == 8;
            inside = spatial
                         ? m_ScriptEngine.ExecuteCommand(command->native, h, F(1), F(2), F(3), F(4), F(5), F(6), 0)
                         : m_ScriptEngine.ExecuteCommand(command->native, h, F(1), F(2), F(3), F(4), 0);
            CVector center{F(1), F(2), spatial ? F(3) : -1000.f};
            if (inside && h == m_Player.m_nActor && d.operation == scm::eOperation::LocateCharOnFoot3d)
                m_EntryExitMgr.CheckScriptEntry(center);
            if (highlight)
            {
                CVector extent{F(spatial ? 4 : 3), F(spatial ? 5 : 4), spatial ? F(6) : -1000.f};
                if (command->target == Area)
                {
                    extent = (extent - center) * .5f;
                    center = center + extent;
                }
                m_Markers.Highlight(t.m_nOwnerId, center, std::min(std::abs(extent.x), std::abs(extent.y)),
                                    m_nArea);
            }
        }
        else
        {
            const int target = a[1].AsInt();
            if (!valid(command->target, target))
                return false;
            inside = a.size() == 6 ? m_ScriptEngine.ExecuteCommand(command->native, h, target, F(2), F(3), F(4), 0)
                                   : m_ScriptEngine.ExecuteCommand(command->native, h, target, F(2), F(3), 0);
            if (highlight)
            {
                CVector center;
                if (command->target == Object)
                {
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_OBJECT_COORDINATES, target, sa::tScriptOutput{0},
                                                  sa::tScriptOutput{1}, sa::tScriptOutput{2});
                    center = {m_ScriptEngine.GetFloatResult(0), m_ScriptEngine.GetFloatResult(1),
                              m_ScriptEngine.GetFloatResult(2)};
                }
                else
                    center = GetPosition(target, command->target == Car);
                m_Markers.Highlight(t.m_nOwnerId, center, std::min(std::abs(F(2)), std::abs(F(3))), m_nArea);
            }
        }
        t.UpdateCompareFlag(inside, d.neg);
        return true;
    }
} // namespace stories
