#include "Platform/SA/Addresses.h"
#include "Core/Game.h"
namespace vcs
{
    CVector CGame::ReadProbePosition(int id, bool vehicle)
    {
        CRunningScript scratch;
        SCRIPT_VAR x, y, z;
        tScriptCommand q;
        q.op = vehicle ? 0x4d : 0x43;
        q.args = {{SCRIPT_VAR(id)}, {SCRIPT_VAR(), &x}, {SCRIPT_VAR(), &y}, {SCRIPT_VAR(), &z}};
        Require(m_pWorld->ProcessWorldCommands(scratch, q), "VCS position probe");
        return {x.AsFloat(), y.AsFloat(), z.AsFloat()};
    }

    void CGame::PrepareDepthCar(CVector at)
    {
        auto& b = *m_pWorld;
        int donor = 0;
        for (auto [h, owner] : b.m_Vehicles.m_Cars.Entries())
            if (b.IsVehicleValid(h))
            {
                donor = h;
                break;
            }
        Require(donor != 0, "depth test vehicle unavailable");
        b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_MODEL, donor, tScriptOutput{0});
        int model = b.m_ScriptEngine.GetResult();
        b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_CAR, model, at.x, at.y, at.z, tScriptOutput{0});
        m_nDepthCar = b.m_ScriptEngine.GetResult();
        Require(m_nDepthCar > 0, "depth vehicle allocation");
        b.m_Vehicles.m_Cars.Register(m_nDepthCar, 0);
        b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_VEHICLE_AREA_VISIBLE, m_nDepthCar, b.m_nArea);
        CRunningScript scratch;
        tScriptCommand move;
        move.op = 0x4e;
        move.args = {{SCRIPT_VAR(m_nDepthCar)},
                     {SCRIPT_VAR::FromFloat(at.x)},
                     {SCRIPT_VAR::FromFloat(at.y)},
                     {SCRIPT_VAR::FromFloat(at.z)}};
        Require(b.ProcessWorldCommands(scratch, move), "VCS vehicle placement probe");
    }

    void CGame::SampleRender()
    {
        m_nMaxEntities = std::max(m_nMaxEntities, *reinterpret_cast<int*>(sa::addr::VisibleEntityCount));
        m_nMaxLods = std::max(m_nMaxLods, *reinterpret_cast<int*>(sa::addr::VisibleLodCount));
        m_nMaxSuper = std::max(m_nMaxSuper, *reinterpret_cast<int*>(sa::addr::VisibleSuperLodCount));
    }

    void CGame::WorldTest(unsigned ms)
    {
        if (m_bWorldDone)
            return;
        auto& b = *m_pWorld;
        SampleRender();
        if (CGenericGameStorage::Probe(" -vcs-ide-test"))
            return IdeTest(ms);
        if (CGenericGameStorage::Probe(" -vcs-ped-test"))
            return PedTest(ms);
        if (!m_bWorldStarted)
        {
            m_bWorldStarted = true;
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PLAYER_CONTROL, b.m_Player.m_nPlayer, 0);
            m_Output << "WORLD_TEST start total=" << b.m_EntryExitMgr.m_Gates.size() << "\n" << std::flush;
        }
        if (ms < m_nDoorDue)
            return;
        if (m_nDoorIndex == b.m_EntryExitMgr.m_Gates.size())
        {
            m_bWorldDone = true;
            m_Output << "WORLD_TEST end passed=" << m_nDoorSuccess << " total=" << m_nDoorIndex
                     << " entities=" << m_nMaxEntities << " lods=" << m_nMaxLods << " superlods=" << m_nMaxSuper
                     << "\n"
                     << std::flush;
            return;
        }
        auto& g = b.m_EntryExitMgr.m_Gates[m_nDoorIndex];
        if (m_nDoorStep == 0)
        {
            if (b.m_nArea != g.from || !g.from)
                b.SelectArea(g.from, g.entry);
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, b.m_Player.m_nActor);
            auto landing = b.m_EntryExitMgr.m_Gates[m_nDoorIndex ^ 1].land;
            auto normal = landing - g.entry;
            normal.z = 0;
            if (normal.GetLength() < .1f)
                normal = {0, 1, 0};
            normal = normal * (1.f / normal.GetLength());
            b.PlacePed(b.m_Player.m_nActor, landing);
            b.m_Camera.Aim(b.m_ScriptEngine, {g.entry + normal * 4.1f + CVector{normal.y, -normal.x, 2.2f},
                                              g.entry + CVector{0, 0, 1.5f}});
            m_bMarkerSeen = false;
            m_nDoorStep = 3;
            m_nDoorDue = ms + 260;
        }
        else if (m_nDoorStep == 3)
        {
            VcsSnapshot(530000 + unsigned(m_nDoorIndex));
            m_nDoorStep = 5;
            m_nDoorDue = ms + 45;
        }
        else if (m_nDoorStep == 5)
        {
            // A fixed camera four metres back can end up behind a thin wall.
            // Shoot a second view from just above the natural approach path.
            auto delta = b.m_EntryExitMgr.m_Gates[m_nDoorIndex ^ 1].land - g.entry;
            delta.z = 0;
            if (delta.GetLength() < .1f)
                delta = {0, 1, 0};
            auto d = delta * (1.f / delta.GetLength());
            auto camera = g.entry + d * 2.05f + CVector{0, 0, 1.9f};
            b.m_Camera.Aim(b.m_ScriptEngine, {camera, g.entry + CVector{0, 0, 1.7f}});
            m_nDoorStep = 6;
            m_nDoorDue = ms + 140;
        }
        else if (m_nDoorStep == 6)
        {
            VcsSnapshot(540000 + unsigned(m_nDoorIndex));
            m_nDoorStep = 4;
            m_nDoorDue = ms + 45;
        }
        else if (m_nDoorStep == 4)
        {
            m_Output << "MARKER " << m_nDoorIndex << " " << g.name << " area=" << g.from
                     << " submitted=" << m_bMarkerSeen << "\n"
                     << std::flush;
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAMERA_BEHIND_PLAYER);
            b.PlacePed(b.m_Player.m_nActor, g.entry);
            m_nDoorStep = 1;
            m_nDoorDue = ms + 80;
        }
        else if (m_nDoorStep == 1)
        {
            auto p = b.GetPosition(b.m_Player.m_nActor);
            m_bCrossed = b.m_EntryExitMgr.CrossGate(p) == &g;
            if (m_bCrossed && !m_bCarChecked && b.HasExplicitHeight(g.land))
                PrepareDepthCar(g.land + CVector{3.f, 0.f, 0.f});
            if (!m_bCrossed)
                m_Output << "DOOR_MISS " << g.name << " xyz=" << p.x << "," << p.y << "," << p.z << "\n";
            m_nDoorStep = 2;
            m_nDoorDue = ms + (g.land.z < -100.f ? 1600 : 350);
        }
        else
        {
            auto p = b.GetPosition(b.m_Player.m_nActor);
            auto fromScm = ReadProbePosition(b.m_Player.m_nActor, false);
            Require((fromScm - p).GetLength() < .001f, "0043 coordinate mismatch");
            if (m_nDepthCar)
            {
                Require(b.IsVehicleValid(m_nDepthCar), "vehicle lost underground");
                auto pos = ReadProbePosition(m_nDepthCar, true);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_COORDINATES, m_nDepthCar, tScriptOutput{0},
                                                tScriptOutput{1}, tScriptOutput{2});
                CVector raw{b.m_ScriptEngine.GetFloatResult(0), b.m_ScriptEngine.GetFloatResult(1),
                            b.m_ScriptEngine.GetFloatResult(2)};
                m_bCarChecked = (pos - raw).GetLength() < .001f && std::abs(pos.z - g.land.z) < 2.f;
                m_Output << "DEPTH_CAR op=004D native=" << raw.z << " scm=" << pos.z << " ok=" << m_bCarChecked
                         << "\n"
                         << std::flush;
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_CAR, m_nDepthCar);
                b.m_Vehicles.m_Cars.Remove(m_nDepthCar);
                b.m_Vehicles.m_Routes.erase(m_nDepthCar);
                m_nDepthCar = 0;
                Require(m_bCarChecked, "004D underground vehicle coordinate mismatch");
            }
            auto floor = b.Ground(p, "door-check");
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_COORDINATES, b.m_Player.m_nActor,
                                            tScriptOutput{0}, tScriptOutput{1}, tScriptOutput{2});
            auto rawZ = b.m_ScriptEngine.GetFloatResult(2);
            auto d = p - g.land;
            bool ok = m_bCrossed && std::abs(rawZ - p.z) < .001f && b.m_nArea == g.to &&
                      std::hypot(d.x, d.y) < 2.f && std::abs(d.z - 1.f) < 1.8f &&
                      std::abs(p.z - floor - 1.f) < .35f;
            m_nDoorSuccess += ok;
            m_Output << "DOOR " << m_nDoorIndex << " " << g.name << " " << g.from << "->" << g.to << " ok=" << ok
                     << " error=" << d.x << "," << d.y << "," << d.z - 1.f << " floor=" << floor
                     << " rawZ=" << rawZ << " scmZ=" << fromScm.z << "\n"
                     << std::flush;
            if (!ok || g.land.z < -100.f || m_nDoorIndex % 12 == 0)
                VcsSnapshot(520000 + unsigned(m_nDoorIndex));
            m_nDoorIndex++;
            m_nDoorStep = 0;
            m_nDoorDue = ms + 10;
        }
    }
} // namespace vcs
