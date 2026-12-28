#include <limits>
#include "Platform/SA/Addresses.h"
#include "World/World.h"
#include "Core/FileMgr.h"
namespace vcs
{
    CWorld::CWorld(CTheScripts& owner)
        : m_Scripts(owner), m_Radar(owner), m_EntryExitMgr(*this), m_CutsceneMgr(*this), m_Radio(owner)
    {
        m_Weather.Initialise(m_Scripts.m_Log);
        LoadWorld();
        m_Zones.Initialise(m_Scripts.m_Log);
        m_PathFind.Initialise(m_Scripts.m_Log);
        m_Buildings.Initialise(m_Scripts.m_Log);
        m_ModelInfo.Initialise(m_Scripts);
    }

    bool CWorld::IsObjectValid(int id)
    {
        return m_Objects.IsValid(m_ScriptEngine, id);
    }

    bool CWorld::IsPedValid(int id)
    {
        return m_Peds.IsValid(m_ScriptEngine, m_Player, id);
    }

    bool CWorld::IsVehicleValid(int id)
    {
        return m_Vehicles.IsValid(m_ScriptEngine, id);
    }

    void CWorld::CheckDeathArrest()
    {
        auto& vm = m_Scripts.m_VM;
        if (!m_Player.m_bSpawned || m_nMissionFlag < 0 ||
            !vm.m_aScriptSpace.at(m_nMissionFlag).AsInt())
            return;
        auto info = reinterpret_cast<void*>(sa::addr::PlayerPed);
        using Check = bool(__thiscall*)(void*);
        if (!reinterpret_cast<Check>(sa::addr::IsRestartingAfterDeath)(info) &&
            !reinterpret_cast<Check>(sa::addr::IsRestartingAfterArrest)(info))
            return;
        for (auto& script : vm.m_Active)
        {
            auto& t = *script;
            if (t.m_nMissionId < 0 || t.m_bFinished || !t.m_bDeathArrestEnabled ||
                t.m_bDeathArrestExecuted || t.m_Stack.empty())
                continue;
            // Unwind to the caller of the outermost mission subroutine. The
            // original HAS_DEATHARREST_BEEN_EXECUTED selects its cleanup path.
            t.m_nCurrentIP = t.m_Stack.front().ret;
            t.m_nBase = t.m_Stack.front().base;
            t.m_Stack.clear();
            t.m_nLogic = 0;
            t.m_bDeathArrestExecuted = true;
            t.m_nWake = 0;
            vm.m_aScriptSpace.at(m_nMissionFlag) = SCRIPT_VAR(0);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_PRINTS);
            m_Scripts.m_Log << "DEATH_ARREST mission=" << t.m_nMissionId << "\n" << std::flush;
            break;
        }
    }

    void CWorld::Process(unsigned dt)
    {
        if (m_fWorldTimer >= 0.f)
            m_fWorldTimer += dt * .001f;
        if (m_bFreezeClock)
            *reinterpret_cast<u32*>(sa::addr::LastClockTick) =
                *reinterpret_cast<const u32*>(sa::addr::TimeInMilliseconds);
        m_Hud.Process(dt, m_bHudHidden || m_CutsceneMgr.m_bPlaying || !m_bHandedOff);
        m_Vehicles.Process(*this, dt);
        m_Objects.ProcessAttachments();
        m_Objects.UpdateScenery(m_nArea, dt, m_Scripts.m_Log);
        m_Peds.ProcessCombat(*this, m_Scripts.m_VM.m_nClock);
        if (m_Player.m_bSpawned && IsPedValid(m_Player.m_nActor))
        {
            const auto position = GetPosition(m_Player.m_nActor);
            m_Zones.Update(*this, position);
            m_Radio.UpdateZone(m_CutsceneMgr.m_bPlaying ? nullptr : &position);
        }
        else
            m_Radio.UpdateZone(nullptr);
        if (m_Rubbish.m_bVisible && !m_nArea && !m_CutsceneMgr.m_bPlaying && m_Player.m_bSpawned)
            m_Rubbish.Process(GetPosition(m_Player.m_nActor), dt);
        m_Camera.Process(m_ScriptEngine, m_Scripts.m_VM.m_nClock);
    }

    void CWorld::RestoreShells()
    {
        for (auto [item, mask] : m_HiddenShells)
            item[0x1c] = (item[0x1c] & ~0x81u) | mask;
        m_HiddenShells.clear();
    }

    void CWorld::HideStaticCopy(int slot, int area, CVector position)
    {
        // Free-roam interiors can contain the same decoration in the IPL.
        // A script-created breakable must own both collision and visibility.
        auto pool = *reinterpret_cast<u8**>(sa::addr::BuildingPool);
        if (!pool || !area)
            return;
        const int size = *reinterpret_cast<int*>(pool + 8);
        const auto flags = *reinterpret_cast<const u8**>(pool + 4);
        const auto base = *reinterpret_cast<u8**>(pool);
        Require(size > 0 && size < 500000 && flags && base, "building pool");
        for (int k = 0; k < size; ++k)
        {
            auto item = base + k * 0x38;
            if ((flags[k] & 128) || item[0x2f] != area || *reinterpret_cast<uint16_t*>(item + 0x22) != slot)
                continue;
            auto matrix = *reinterpret_cast<u8**>(item + 0x14);
            CVector p;
            std::memcpy(&p, matrix ? matrix + 0x30 : item + 4, sizeof p);
            if ((p - position).GetLength() > .1f)
                continue;
            if (m_HiddenShells.emplace(item, item[0x1c] & 0x81).second)
                m_Scripts.m_Log << "SHELL script model=" << slot << " area=" << area << "\n";
            item[0x1c] &= ~0x81u;
        }
    }

    void CWorld::SwapShells(int id, CVector at)
    {
        // The SA renderer respects areas, but some collision queries still hit the
        // exterior volume. Suppress only the exact exterior entity selected by the
        // PS2 swap, preserving its original visibility and collision bits.
        RestoreShells();
        auto pool = *reinterpret_cast<u8**>(sa::addr::BuildingPool);
        auto size = *reinterpret_cast<int*>(pool + 8);
        auto flags = *reinterpret_cast<const u8**>(pool + 4);
        auto base = *reinterpret_cast<u8**>(pool);
        Require(size > 0 && size < 500000 && flags && base, "building pool");
        // SA's vertical line query considers other areas. In overlapping PS2
        // rooms the upper floor of a different variant can intercept the ray.
        for (int k = 0; k < size; k++)
        {
            if (flags[k] & 128)
                continue;
            auto item = base + k * 0x38;
            if (!item[0x2f] || item[0x2f] == 13 || item[0x2f] == id || !(item[0x1c] & 1))
                continue;
            m_HiddenShells.emplace(item, item[0x1c] & 0x81);
            item[0x1c] &= ~1u;
        }
        if (!id)
            return;
        auto others = m_HiddenShells.size();
        for (const auto& [object, state] : m_Objects.m_State)
            if (state.sceneryArea == id && state.scenerySlot >= 0 && IsObjectValid(object))
                HideStaticCopy(state.scenerySlot, id, state.sceneryPosition);
        for (auto& shell : m_Shells)
        {
            if (shell.area != id || (at - shell.position).GetLength() > 500.f)
                continue;
            for (int k = 0; k < size; k++)
            {
                if (flags[k] & 128)
                    continue;
                auto item = base + k * 0x38;
                if (*reinterpret_cast<unsigned short*>(item + 0x22) != shell.slot || item[0x2f] != 0)
                    continue;
                auto matrix = *reinterpret_cast<u8**>(item + 0x14);
                CVector p;
                memcpy(&p, matrix ? matrix + 0x30 : item + 4, sizeof p);
                if ((p - shell.position).GetLength() > .1f)
                    continue;
                m_HiddenShells.emplace(item, item[0x1c] & 0x81);
                item[0x1c] &= ~0x81u;
            }
        }
        m_Scripts.m_Log << "SHELL disabled=" << m_HiddenShells.size() - others << " area=" << id << "\n"
                        << std::flush;
    }

    void CWorld::LoadWorld()
    {
        std::ifstream f(fs::path(rootDir) / "data/maps/rooms.tsv"), e(fs::path(rootDir) / "data/maps/enex.tsv");
        std::ifstream shellFile(fs::path(rootDir) / "data/maps/shells.tsv");
        Shell s;
        while (shellFile >> s.area >> s.slot >> s.position.x >> s.position.y >> s.position.z)
            m_Shells.push_back(s);
        u32 hash;
        int state;
        Room a;
        CEntryExitManager::Gate g;
        while (f >> hash >> state >> a.area >> a.center.x >> a.center.y >> a.center.z >> a.radius)
            m_Rooms[{hash, state}] = a;
        while (e >> g.name >> g.from >> g.entry.x >> g.entry.y >> g.entry.z >> g.width >> g.depth >> g.yaw >>
               g.to >> g.land.x >> g.land.y >> g.land.z >> g.heading)
            m_EntryExitMgr.m_Gates.push_back(g);
        Require(!m_Rooms.empty() && !m_EntryExitMgr.m_Gates.empty() && e.eof(), "invalid VCS world metadata");
        SwapShells(0, {});
        m_Scripts.m_Log << "WORLD swaps=" << m_Rooms.size() << " enex=" << m_EntryExitMgr.m_Gates.size() / 2;
        for (auto addr : {sa::addr::BuildingPool, sa::addr::ObjectPool, sa::addr::DummyPool})
        {
            auto pool = *reinterpret_cast<u8**>(addr);
            if (!pool)
                continue;
            auto size = *reinterpret_cast<int*>(pool + 8);
            auto slots = *reinterpret_cast<const u8**>(pool + 4);
            if (slots && size > 0 && size < 500000)
            {
                int used = 0;
                for (int k = 0; k < size; k++)
                    used += !(slots[k] & 128);
                m_Scripts.m_Log << " pool=" << used << "/" << size;
            }
        }
        m_Scripts.m_Log << "\n" << std::flush;
    }

    void CWorld::SelectArea(int id, CVector at)
    {
        SwapShells(id, at);
        m_nArea = id;
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_AREA_VISIBLE, id);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_AREA_VISIBLE, m_Player.m_nActor, id);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, at.x, at.y);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, at.x, at.y, at.z);
        m_Scripts.m_Log << "AREA " << id << " xyz=" << at.x << "," << at.y << "," << at.z << "\n" << std::flush;
    }

    int CWorld::GetActiveArea(CVector at) const
    {
        // A swap may precede a warp from outside the room's bounds. Resolve
        // the destination against active shells, including actors created before the player.
        float nearest = std::numeric_limits<float>::max();
        int area = m_nArea;
        for (auto& [hash, state] : m_States)
        {
            auto it = m_Rooms.find({hash, state});
            if (it == m_Rooms.end())
                continue;
            auto& room = it->second;
            float distance = (at - room.center).GetLength();
            if (distance <= room.radius && distance < nearest)
            {
                nearest = distance;
                area = room.area;
            }
        }
        return area;
    }

    bool CWorld::SetSwap(u32 hash, int state)
    {
        // US PS2 0x23D3A0 walks the swap table. An exterior scene may pass
        // an unregistered key. No entry changes and no state is allocated.
        const auto first = m_Rooms.lower_bound({hash, std::numeric_limits<int>::min()});
        if (first == m_Rooms.end() || first->first.first != hash)
        {
            m_Scripts.m_Log << "SWAP unmatched hash=" << hash << " state=" << state << "\n";
            return true;
        }
        const auto current = m_States.find(hash);
        const int old = current == m_States.end() ? 0 : current->second;
        auto from = m_Rooms.find({hash, old}), to = m_Rooms.find({hash, state});
        // State zero restores the base IPL, which has no separate room entry.
        if (from == m_Rooms.end() && to == m_Rooms.end() && state != 0)
            return false;
        m_States[hash] = state;
        if (m_Player.m_bSpawned)
        {
            auto p = GetPosition(m_Player.m_nActor);
            if (to != m_Rooms.end() && (p - to->second.center).GetLength() <= to->second.radius + 3.f)
                SelectArea(to->second.area, to->second.center);
            else if (from != m_Rooms.end() && m_nArea == from->second.area)
                SelectArea(0, p);
        }
        m_Scripts.m_Log << "SWAP " << hash << " state=" << state << " area=" << m_nArea << "\n" << std::flush;
        return true;
    }

    CVector CWorld::ResolveScriptGround(CVector p)
    {
        // US 0x3D0424 (create car), 0x3D0EE8 (move car), 0x412B54 (move ped), 0x416AD8 (exit car).
        // These commands retain negative interior heights between the sentinels.
        if (p.z == -100.f || p.z <= -250.f)
            p.z = reinterpret_cast<float(__cdecl*)(float, float)>(sa::addr::FindGroundZForCoord)(p.x, p.y);
        return p;
    }

    bool CWorld::HasExplicitHeight(CVector p)
    {
        return p.z <= -100.f && p.z > -1000.f;
    }

    void CWorld::PlaceDeep(NativeEntity type, int handle, CVector at, bool useBase)
    {
        auto entity = reinterpret_cast<u8*(__cdecl*)(int)>(uintptr_t(type))(handle);
        Require(entity != nullptr, "missing underground entity");
        if (useBase && type != NativeEntity::Object)
            at.z += reinterpret_cast<float(__thiscall*)(void*)>(
                sa::addr::GetDistanceFromCentreOfMassToBaseOfModel)(entity);
        auto methods = *reinterpret_cast<uintptr_t**>(entity);
        reinterpret_cast<void(__thiscall*)(void*, CVector, bool)>(methods[0x38 / sizeof(void*)])(entity, at,
                                                                                                 false);
    }

    void CWorld::PlacePed(int h, CVector at, bool detach)
    {
        if (HasExplicitHeight(at))
        {
            if (m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, h))
            {
                if (detach)
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_WARP_CHAR_FROM_CAR_TO_COORD, h, at.x, at.y, at.z);
                else
                {
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN, h, tScriptOutput{0});
                    PlaceVehicle(m_ScriptEngine.GetResult(), at);
                    return;
                }
            }
            PlaceDeep(NativeEntity::Ped, h, at);
        }
        else
            m_ScriptEngine.ExecuteCommand(detach &&
                                                  m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, h)
                                              ? sa::COMMAND_WARP_CHAR_FROM_CAR_TO_COORD
                                              : sa::COMMAND_SET_CHAR_COORDINATES,
                                          h, at.x, at.y, at.z);
    }

    void CWorld::PlaceVehicle(int h, CVector at)
    {
        if (HasExplicitHeight(at))
            PlaceDeep(NativeEntity::Vehicle, h, at);
        else
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES, h, at.x, at.y, at.z);

        // SA normally seats occupants on their next process tick. A script can
        // lock controls immediately after moving a car. KeepAreaAroundPlayerClear
        // would then remove vehicles near the old seat during moving-list iteration.
        for (const auto& [ped, state] : m_Peds.m_State)
        {
            if (!IsPedValid(ped) || !m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, h))
                continue;
            auto actor = reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetPed)(ped);
            if (actor)
                reinterpret_cast<void(__thiscall*)(void*)>(sa::addr::SetPedPositionInCar)(actor);
        }
    }

    void CWorld::UpdateRadar()
    {
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_DISPLAY_RADAR,
                                      int(!m_bHudHidden && !m_bRadarHidden && !m_bInteriorRadarHidden));
    }

    void CWorld::BeginPadFrame()
    {
        if (m_bPadRead)
            m_bPadWasDown = m_bPadPressed;
        m_bPadRead = false;
        m_bPadPressed = m_bSkipPending && !m_bPadWasDown;
    }

    CVector CWorld::GetPosition(int h, bool vehicle)
    {
        m_ScriptEngine.ExecuteCommand(vehicle ? sa::COMMAND_GET_CAR_COORDINATES : sa::COMMAND_GET_CHAR_COORDINATES,
                                      h, tScriptOutput{0}, tScriptOutput{1}, tScriptOutput{2});
        return {m_ScriptEngine.GetFloatResult(0), m_ScriptEngine.GetFloatResult(1),
                m_ScriptEngine.GetFloatResult(2)};
    }

    float CWorld::Ground(const CVector& p, const char* origin)
    {
        bool hit = false;
        u8* building = nullptr;
        float z = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
            sa::addr::FindGroundZFor3DCoord)(p.x, p.y, p.z + .25f, &hit, &building);
        auto pedBase = *reinterpret_cast<u8**>(sa::addr::PlayerPed);
        m_Scripts.m_Log << "GROUND " << origin << " player=" << std::setprecision(8) << p.x << "," << p.y << ","
                        << p.z << " z=" << z
                        << " model=" << (building ? *reinterpret_cast<unsigned short*>(building + 0x22) : 0)
                        << " area=" << int(pedBase[0x2f]) << " collision=" << int(pedBase[0x1c] & 1) << "\n"
                        << std::setprecision(6) << std::flush;
        return hit ? z : p.z;
    }

    void CWorld::SkipCutscene()
    {
        if (!m_Player.m_bSpawned || (m_bHandedOff && !m_CutsceneMgr.m_bPlaying && !m_bHudHidden))
            return;
        if (m_CutsceneMgr.m_bPlaying)
            m_CutsceneMgr.SkipCutscene();
        else
        {
            m_bSkipPending = true;
            // Keep the voice alive until the script's audio wait sees the
            // pad edge. Resetting it here exits that loop before GET_PAD_STATE.
        }
    }
} // namespace vcs
