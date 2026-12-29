#include "World/World.h"
#include "Game/VCS/ScriptCommands.h"
#include "Game/VCS/ScriptSignatures.h"

namespace stories
{
    using enum stories::vcs::eScriptCommands;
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
            vcs::eScriptCommands vcs;
            sa::eScriptCommands native;
            eLocation subject, target;
        };

        // VCS and SA use different instruction numbers, including gaps in each family.
        using enum eLocation;
        constexpr tLocationCommand Commands[] = {
            {COMMAND_IS_CHAR_IN_AREA_2D, sa::COMMAND_IS_CHAR_IN_AREA_2D, Char, Area},
            {COMMAND_IS_CHAR_IN_AREA_3D, sa::COMMAND_IS_CHAR_IN_AREA_3D, Char, Area},
            {COMMAND_IS_CAR_IN_AREA_2D, sa::COMMAND_IS_CAR_IN_AREA_2D, Car, Area},
            {COMMAND_IS_CAR_IN_AREA_3D, sa::COMMAND_IS_CAR_IN_AREA_3D, Car, Area},
            {COMMAND_LOCATE_CHAR_ANY_MEANS_2D, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_2D, Char, Point},
            {COMMAND_LOCATE_CHAR_ON_FOOT_2D, sa::COMMAND_LOCATE_CHAR_ON_FOOT_2D, Char, Point},
            {COMMAND_LOCATE_CHAR_IN_CAR_2D, sa::COMMAND_LOCATE_CHAR_IN_CAR_2D, Char, Point},
            {COMMAND_LOCATE_STOPPED_CHAR_ANY_MEANS_2D, sa::COMMAND_LOCATE_STOPPED_CHAR_ANY_MEANS_2D, Char, Point},
            {COMMAND_LOCATE_STOPPED_CHAR_ON_FOOT_2D, sa::COMMAND_LOCATE_STOPPED_CHAR_ON_FOOT_2D, Char, Point},
            {COMMAND_LOCATE_STOPPED_CHAR_IN_CAR_2D, sa::COMMAND_LOCATE_STOPPED_CHAR_IN_CAR_2D, Char, Point},
            {COMMAND_LOCATE_CHAR_ANY_MEANS_CHAR_2D, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_CHAR_2D, Char, Char},
            {COMMAND_LOCATE_CHAR_ON_FOOT_CHAR_2D, sa::COMMAND_LOCATE_CHAR_ON_FOOT_CHAR_2D, Char, Char},
            {COMMAND_LOCATE_CHAR_IN_CAR_CHAR_2D, sa::COMMAND_LOCATE_CHAR_IN_CAR_CHAR_2D, Char, Char},
            {COMMAND_LOCATE_CHAR_ANY_MEANS_3D, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_3D, Char, Point},
            {COMMAND_LOCATE_CHAR_ON_FOOT_3D, sa::COMMAND_LOCATE_CHAR_ON_FOOT_3D, Char, Point},
            {COMMAND_LOCATE_CHAR_IN_CAR_3D, sa::COMMAND_LOCATE_CHAR_IN_CAR_3D, Char, Point},
            {COMMAND_LOCATE_STOPPED_CHAR_ANY_MEANS_3D, sa::COMMAND_LOCATE_STOPPED_CHAR_ANY_MEANS_3D, Char, Point},
            {COMMAND_LOCATE_STOPPED_CHAR_ON_FOOT_3D, sa::COMMAND_LOCATE_STOPPED_CHAR_ON_FOOT_3D, Char, Point},
            {COMMAND_LOCATE_STOPPED_CHAR_IN_CAR_3D, sa::COMMAND_LOCATE_STOPPED_CHAR_IN_CAR_3D, Char, Point},
            {COMMAND_LOCATE_CHAR_ANY_MEANS_CHAR_3D, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_CHAR_3D, Char, Char},
            {COMMAND_LOCATE_CHAR_ON_FOOT_CHAR_3D, sa::COMMAND_LOCATE_CHAR_ON_FOOT_CHAR_3D, Char, Char},
            {COMMAND_LOCATE_CHAR_IN_CAR_CHAR_3D, sa::COMMAND_LOCATE_CHAR_IN_CAR_CHAR_3D, Char, Char},
            {COMMAND_IS_CHAR_IN_AREA_ON_FOOT_2D, sa::COMMAND_IS_CHAR_IN_AREA_ON_FOOT_2D, Char, Area},
            {COMMAND_IS_CHAR_IN_AREA_IN_CAR_2D, sa::COMMAND_IS_CHAR_IN_AREA_IN_CAR_2D, Char, Area},
            {COMMAND_IS_CHAR_STOPPED_IN_AREA_2D, sa::COMMAND_IS_CHAR_STOPPED_IN_AREA_2D, Char, Area},
            {COMMAND_IS_CHAR_STOPPED_IN_AREA_ON_FOOT_2D, sa::COMMAND_IS_CHAR_STOPPED_IN_AREA_ON_FOOT_2D, Char,
             Area},
            {COMMAND_IS_CHAR_STOPPED_IN_AREA_IN_CAR_2D, sa::COMMAND_IS_CHAR_STOPPED_IN_AREA_IN_CAR_2D, Char, Area},
            {COMMAND_IS_CHAR_IN_AREA_ON_FOOT_3D, sa::COMMAND_IS_CHAR_IN_AREA_ON_FOOT_3D, Char, Area},
            {COMMAND_IS_CHAR_IN_AREA_IN_CAR_3D, sa::COMMAND_IS_CHAR_IN_AREA_IN_CAR_3D, Char, Area},
            {COMMAND_IS_CHAR_STOPPED_IN_AREA_3D, sa::COMMAND_IS_CHAR_STOPPED_IN_AREA_3D, Char, Area},
            {COMMAND_IS_CHAR_STOPPED_IN_AREA_ON_FOOT_3D, sa::COMMAND_IS_CHAR_STOPPED_IN_AREA_ON_FOOT_3D, Char,
             Area},
            {COMMAND_IS_CHAR_STOPPED_IN_AREA_IN_CAR_3D, sa::COMMAND_IS_CHAR_STOPPED_IN_AREA_IN_CAR_3D, Char, Area},
            {COMMAND_IS_CAR_STOPPED_IN_AREA_2D, sa::COMMAND_IS_CAR_STOPPED_IN_AREA_2D, Car, Area},
            {COMMAND_IS_CAR_STOPPED_IN_AREA_3D, sa::COMMAND_IS_CAR_STOPPED_IN_AREA_3D, Car, Area},
            {COMMAND_LOCATE_CAR_2D, sa::COMMAND_LOCATE_CAR_2D, Car, Point},
            {COMMAND_LOCATE_STOPPED_CAR_2D, sa::COMMAND_LOCATE_STOPPED_CAR_2D, Car, Point},
            {COMMAND_LOCATE_CAR_3D, sa::COMMAND_LOCATE_CAR_3D, Car, Point},
            {COMMAND_LOCATE_STOPPED_CAR_3D, sa::COMMAND_LOCATE_STOPPED_CAR_3D, Car, Point},
            {COMMAND_LOCATE_CHAR_ANY_MEANS_CAR_2D, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_CAR_2D, Char, Car},
            {COMMAND_LOCATE_CHAR_ON_FOOT_CAR_2D, sa::COMMAND_LOCATE_CHAR_ON_FOOT_CAR_2D, Char, Car},
            {COMMAND_LOCATE_CHAR_IN_CAR_CAR_2D, sa::COMMAND_LOCATE_CHAR_IN_CAR_CAR_2D, Char, Car},
            {COMMAND_LOCATE_CHAR_ANY_MEANS_CAR_3D, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_CAR_3D, Char, Car},
            {COMMAND_LOCATE_CHAR_ON_FOOT_CAR_3D, sa::COMMAND_LOCATE_CHAR_ON_FOOT_CAR_3D, Char, Car},
            {COMMAND_LOCATE_CHAR_IN_CAR_CAR_3D, sa::COMMAND_LOCATE_CHAR_IN_CAR_CAR_3D, Char, Car},
            {COMMAND_LOCATE_CHAR_ANY_MEANS_OBJECT_2D, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_OBJECT_2D, Char, Object},
            {COMMAND_LOCATE_CHAR_ON_FOOT_OBJECT_2D, sa::COMMAND_LOCATE_CHAR_ON_FOOT_OBJECT_2D, Char, Object},
            {COMMAND_LOCATE_CHAR_IN_CAR_OBJECT_2D, sa::COMMAND_LOCATE_CHAR_IN_CAR_OBJECT_2D, Char, Object},
            {COMMAND_LOCATE_CHAR_ANY_MEANS_OBJECT_3D, sa::COMMAND_LOCATE_CHAR_ANY_MEANS_OBJECT_3D, Char, Object},
            {COMMAND_LOCATE_CHAR_ON_FOOT_OBJECT_3D, sa::COMMAND_LOCATE_CHAR_ON_FOOT_OBJECT_3D, Char, Object},
            {COMMAND_LOCATE_CHAR_IN_CAR_OBJECT_3D, sa::COMMAND_LOCATE_CHAR_IN_CAR_OBJECT_3D, Char, Object},
            {COMMAND_LOCATE_OBJECT_2D, sa::COMMAND_LOCATE_OBJECT_2D, Object, Point},
            {COMMAND_LOCATE_OBJECT_3D, sa::COMMAND_LOCATE_OBJECT_3D, Object, Point},
            {COMMAND_IS_OBJECT_IN_AREA_2D, sa::COMMAND_IS_OBJECT_IN_AREA_2D, Object, Area},
            {COMMAND_IS_OBJECT_IN_AREA_3D, sa::COMMAND_IS_OBJECT_IN_AREA_3D, Object, Area},
        };

        constexpr auto Lookup = []
        {
            std::array<const tLocationCommand*, std::size(vcs::operandCounts)> table{};
            for (auto& command : Commands)
                table[command.vcs] = &command;
            return table;
        }();
    } // namespace

    bool CWorld::ProcessLocateCommands(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        const auto* command = d.op < Lookup.size() ? Lookup[d.op] : nullptr;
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
            if (inside && h == m_Player.m_nActor && d.op == COMMAND_LOCATE_CHAR_ON_FOOT_3D)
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
