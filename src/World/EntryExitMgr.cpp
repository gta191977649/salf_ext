#include "Platform/SA/Addresses.h"
#include "World/EntryExitMgr.h"
#include "World/World.h"
namespace stories
{
    CEntryExitManager::CEntryExitManager(CWorld& owner) : m_World(owner) {}

    bool CEntryExitManager::IsEntryExitActive(const Gate& g) const
    {
        if (g.from != m_World.m_nArea)
            return false;
        for (auto& k : m_Gates)
        {
            if (k.from != m_World.m_nArea || (k.entry - g.entry).GetLength() >= .1f)
                continue;
            if (!m_LastEntrance.empty() && k.name == m_LastEntrance)
                return &k == &g;
        }
        for (auto& k : m_Gates)
        {
            if (&k == &g)
                return true;
            if (k.from == m_World.m_nArea && (k.entry - g.entry).GetLength() < .1f)
                return false;
        }
        return true;
    }

    void CEntryExitManager::CheckScriptEntry(CVector target)
    {
        // An active script can own the door (e.g. an on-foot volume followed by
        // a building swap). Do not run an automatic transition over its fade.
        for (auto& g : m_Gates)
            if (g.from == m_World.m_nArea && (g.entry - target).GetLength() < 2.25f)
            {
                m_nScriptEntryUntil = m_World.m_Scripts.m_VM.m_nClock + 600;
                return;
            }
    }

    bool CEntryExitManager::DrawEntrances(const Gate* watched)
    {
        if (!m_World.m_Player.m_bSpawned || m_World.m_bHudHidden)
            return false;
        auto camera = reinterpret_cast<u8*>(sa::addr::TheCamera);
        auto matrix = *reinterpret_cast<u8**>(camera + 0x14);
        CVector eye;
        memcpy(&eye, matrix ? matrix + 0x30 : camera + 4, sizeof eye);
        bool seen = false;
        for (auto& g : m_Gates)
        {
            if (g.from != m_World.m_nArea)
                continue;
            if ((g.entry - eye).GetLength() >= 40.f || !IsEntryExitActive(g))
                continue;
            // Some PS2 triggers specify actor height and others floor height.
            // A second metre above actor height puts the cone inside a lintel.
            CVector center = g.entry;
            bool hit = false;
            const float floor = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
                sa::addr::FindGroundZFor3DCoord)(center.x, center.y, center.z + .25f, &hit, nullptr);
            if (hit && floor <= center.z + .1f && floor > center.z - 1.8f)
                center.z = floor + 1.f;
            if (!reinterpret_cast<bool(__thiscall*)(void*, const CVector&, float)>(sa::addr::IsSphereVisible)(
                    reinterpret_cast<void*>(sa::addr::TheCamera), center, 1.f))
                continue;
            // CEntryExitManager uses the native yellow, non-colliding cone,
            // one unit above its entrance center (two above the floor).
            CVector pos = center + CVector{0, 0, 1.f};
            using PlaceCone = void(__cdecl*)(u32, CVector&, float, u8, u8, u8, u8, uint16_t, float, int16_t, bool);
            reinterpret_cast<PlaceCone>(sa::addr::PlaceMarkerCone)(u32(uintptr_t(&g)), pos, 2.f, 255, 255, 0, 255,
                                                                   1024, 1.f, 5, false);
            if (&g == watched)
                seen = true;
        }
        return seen;
    }

    void CEntryExitManager::Travel()
    {
        if (!m_World.m_Player.m_bSpawned || m_World.m_bHudHidden ||
            !m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_PLAYER_CONTROL_ON, m_World.m_Player.m_nPlayer))
            return;
        if (!m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, m_World.m_Player.m_nActor))
        {
            auto before = m_pPendingGate;
            m_pPendingGate = nullptr;
            if (m_World.m_Scripts.m_VM.m_nClock >= m_nLastGate + 1500)
                CrossGate(m_World.GetPosition(m_World.m_Player.m_nActor), true, before);
        }
        else
            m_pPendingGate = nullptr;
    }

    bool CEntryExitManager::Contains(const Gate& g, CVector p)
    {
        auto v = p - g.entry;
        if (std::abs(v.z - 1.f) > 1.8f || v.GetLength() > 8)
            return false;
        float th = g.yaw * .0174532925f, c = std::cos(th), s = std::sin(th);
        return std::abs(v.x * c + v.y * s) <= g.width * .5f && std::abs(v.y * c - v.x * s) <= g.depth * .5f;
    }

    void CEntryExitManager::OnScriptPlacement(CVector p)
    {
        // A scripted exit can land inside the entry trigger. Require the
        // player to leave the doorway before allowing an automatic re-entry.
        m_pPendingGate = m_pLandingGate = nullptr;
        for (auto& gate : m_Gates)
            if (IsEntryExitActive(gate) && Contains(gate, p))
            {
                m_pLandingGate = &gate;
                break;
            }
    }

    static bool FindLanding(const CEntryExitManager::Gate& gate, CVector& landing)
    {
        const auto ground = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
            sa::addr::FindGroundZFor3DCoord);
        // The converter offsets the destination two metres from the return
        // trigger. A closed shell or a stair can occupy part of that offset.
        const float radians = gate.heading * .0174532925f;
        const CVector forward{-std::sin(radians), std::cos(radians), 0.f};
        const CVector side{forward.y, -forward.x, 0.f};
        constexpr float reach = 1.8f;
        for (const float distance : {0.f, .5f, 1.f, 1.5f})
        {
            for (const auto& direction : {forward * -1.f, forward, side, side * -1.f})
            {
                auto point = gate.land + direction * distance;
                bool hit = false;
                const float start = point.z + reach;
                const float floor = ground(point.x, point.y, start, &hit, nullptr);
                // A ray starting inside a solid can report its own origin.
                if (hit && floor < start - .01f && floor > point.z - reach)
                {
                    landing = {point.x, point.y, floor};
                    return true;
                }
                if (!distance)
                    break;
            }
        }
        return false;
    }

    const CEntryExitManager::Gate* CEntryExitManager::CrossGate(CVector p, bool automatic, const Gate* before)
    {
        if (automatic && m_pLandingGate)
        {
            if (m_pLandingGate->from == m_World.m_nArea && Contains(*m_pLandingGate, p))
                return nullptr;
            m_pLandingGate = nullptr;
        }
        for (auto& g : m_Gates)
        {
            if (!IsEntryExitActive(g) || !Contains(g, p))
                continue;
            if (automatic)
            {
                m_pPendingGate = &g;
                if (before != &g)
                    m_nEnteredGateAt = m_World.m_Scripts.m_VM.m_nClock;
                if (m_World.m_Scripts.m_VM.m_nClock < m_nEnteredGateAt + 200)
                    return nullptr;
                if (m_World.m_Scripts.m_VM.m_nClock < m_nScriptEntryUntil)
                {
                    for (auto& t : m_World.m_Scripts.m_VM.m_Active)
                        if (t->m_nMissionId >= 0 && !t->m_bFinished)
                            return nullptr;
                }
                m_pPendingGate = nullptr;
            }
            auto prev = m_World.m_nArea;
            m_World.SelectArea(g.to, g.land);
            CVector landing;
            m_nLastGate = m_World.m_Scripts.m_VM.m_nClock;
            if (!FindLanding(g, landing))
            {
                m_World.m_Scripts.m_Log << "ENEX rejected unsafe landing " << g.name
                                        << " expected=" << g.land.z << "\n" << std::flush;
                m_World.SelectArea(prev, p);
                return nullptr;
            }
            m_LastEntrance = g.to ? g.name : "";
            // The native ENEX path bypasses the SCM interior exit routine.
            // Release only the 0492 flag, preserving any explicit 035A request.
            if (prev && !g.to && m_World.m_bInteriorRadarHidden)
            {
                m_World.m_bInteriorRadarHidden = false;
                m_World.UpdateRadar();
            }
            m_World.PlacePed(m_World.m_Player.m_nActor, landing);
            OnScriptPlacement(m_World.GetPosition(m_World.m_Player.m_nActor));
            m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, m_World.m_Player.m_nActor,
                                                  g.heading);
            m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAMERA_BEHIND_PLAYER);
            m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
            m_World.m_Scripts.m_Log << "ENEX " << g.name << " area=" << m_World.m_nArea << " floor=" << landing.z << "\n"
                                    << std::flush;
            return &g;
        }
        return nullptr;
    }
} // namespace stories
