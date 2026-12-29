#include "Scripts/ScriptMarkers.h"

namespace stories
{
    u32 CScriptMarkers::NextId()
    {
        // Separate these render IDs from SA pool references, script IPs and ENEX pointers.
        return 0xe0000000u | (++m_nNextId & 0x0fffffffu);
    }

    bool CScriptMarkers::SamePosition(CVector a, CVector b)
    {
        return std::abs(a.x - b.x) < .1f && std::abs(a.y - b.y) < .1f &&
               (a.z <= -1000.f || b.z <= -1000.f || std::abs(a.z - b.z) < 1.5f);
    }

    bool CScriptMarkers::HasNativeSphere(CVector position, const uint64_t* owner) const
    {
        return std::ranges::any_of(
            m_NativePositions, [&](const auto& p)
            { return SamePosition(p.second, position) && (!owner || m_Spheres.Entries().at(p.first) == *owner); });
    }

    void CScriptMarkers::AddBlip(int id, uint64_t owner, const CVector* objective, int area, const CVector* position)
    {
        m_Blips.Register(id, owner);
        m_Destinations.erase(id);
        m_RadarPoints.erase(id);
        m_PedBlips.erase(id);
        if (const auto* point = position ? position : objective)
            m_RadarPoints[id] = {*point, false};
        if (!objective)
            return;
        // BLIP_COORD on SA only draws on the radar. Use SA's contact point size
        // for mission destinations with no authored radius.
        m_Destinations[id] = {{*objective, 2.f, area, NextId(), owner}, true, HasNativeSphere(*objective, &owner)};
    }

    size_t CScriptMarkers::MarkExteriorBlips(CVector centre, float radius)
    {
        // The PS2 0x1156A8 loop sets bit 4 for every active point outside the
        // radius, or all points at zero. The original map uses world XYZ, so
        // exterior points retain those coordinates across interior transitions.
        size_t count = 0;
        for (auto& [id, point] : m_RadarPoints)
        {
            auto d = point.position - centre;
            if (radius != 0.f && d.x * d.x + d.y * d.y + d.z * d.z < radius * radius)
                continue;
            if (!std::exchange(point.exterior, true))
                ++count;
            if (auto it = m_Destinations.find(id); it != m_Destinations.end())
                it->second.marker.area = 0;
        }
        return count;
    }

    CScriptMarkers::tCylinder& CScriptMarkers::Checkpoint(uint64_t owner, int area, CVector position)
    {
        // Coordinate blips own the race markers. Unassociated debug draws last a tick.
        for (auto& [id, dest] : m_Destinations)
        {
            auto& marker = dest.marker;
            if (marker.owner == owner && marker.area == area && SamePosition(marker.position, position))
                return marker;
        }
        for (auto& marker : m_Highlights)
            if (marker.owner == owner && marker.area == area && SamePosition(marker.position, position))
                return marker;
        return m_Highlights.emplace_back(tCylinder{position, 0.f, area, NextId(), owner});
    }

    bool CScriptMarkers::HasBlip(int id) const
    {
        return m_Blips.Contains(id);
    }

    void CScriptMarkers::AddPedBlip(int id, uint64_t owner, int ped)
    {
        AddBlip(id, owner, nullptr, 0);
        m_PedBlips.emplace(id, tPedBlip{ped});
    }

    void CScriptMarkers::SetPedBlipColour(int id, int colour)
    {
        if (auto it = m_PedBlips.find(id); it != m_PedBlips.end())
            it->second.colour = colour;
    }

    bool CScriptMarkers::IsEnemyTarget(int ped, uint64_t owner, bool attackingPlayer) const
    {
        bool marked = false, visible = false;
        for (const auto& [id, blip] : m_PedBlips)
        {
            if (blip.ped != ped)
                continue;
            // VCS character blips start red. A friendly or unrelated marker takes precedence.
            if (blip.colour != 0 || m_Blips.Entries().at(id) != owner)
                return false;
            marked = true;
            visible |= blip.visible;
        }
        return marked ? visible : attackingPlayer;
    }

    void CScriptMarkers::SetDisplay(int id, int display)
    {
        if (auto it = m_PedBlips.find(id); it != m_PedBlips.end())
            it->second.visible = display != 0;
        if (auto it = m_Destinations.find(id); it != m_Destinations.end())
            it->second.enabled = (display & 1) != 0;
    }

    std::vector<int> CScriptMarkers::ClearBlips()
    {
        std::vector<int> handles;
        for (auto [id, owner] : m_Blips.Entries())
            handles.push_back(id);
        for (int id : handles)
            RemoveBlip(id);
        return handles;
    }

    bool CScriptMarkers::RemoveBlip(int id)
    {
        m_Destinations.erase(id);
        m_RadarPoints.erase(id);
        m_PedBlips.erase(id);
        return m_Blips.Remove(id);
    }

    void CScriptMarkers::AddNativeSphere(int id, uint64_t owner, CVector position)
    {
        m_Spheres.Register(id, owner);
        m_NativePositions[id] = position;
        // An explicit ADD_SPHERE/REMOVE_SPHERE pair owns the visual lifetime,
        // even if the radar blip outlives it or was issued first.
        for (auto& [handle, dest] : m_Destinations)
            if (dest.marker.owner == owner && SamePosition(dest.marker.position, position))
                dest.hasSphere = true;
    }

    bool CScriptMarkers::RemoveNativeSphere(int id)
    {
        m_NativePositions.erase(id);
        return m_Spheres.Remove(id);
    }

    int CScriptMarkers::CreateCorona(tCorona corona)
    {
        // SLUS 405820 returns the counter before incrementing it.
        const auto id = int(m_nNextCorona++);
        m_Coronas.emplace(id, corona);
        return id;
    }

    void CScriptMarkers::DeleteCorona(int id)
    {
        m_Coronas.erase(id);
    }

    int CScriptMarkers::AddAreaSphere(uint64_t owner, CVector position, float radius, int area)
    {
        // 0479 / 047A have a separate handle space. In particular the safehouse
        // exit must not leak through the walls into the exterior world.
        const auto markerId = NextId();
        const int handle = int(markerId & 0x0fffffffu);
        m_AreaHandles.Register(handle, owner);
        m_AreaSpheres[handle] = {position, radius, area, markerId, owner};
        return handle;
    }

    void CScriptMarkers::RemoveAreaSphere(int id)
    {
        if (m_AreaHandles.Remove(id))
            m_AreaSpheres.erase(id);
    }

    void CScriptMarkers::Highlight(uint64_t owner, CVector position, float radius, int area)
    {
        // Reuse the render ID while a loop renews the same marker every tick.
        auto found = std::ranges::find_if(m_Visible,
                                          [&](const auto& m)
                                          {
                                              return m.owner == owner && m.area == area && m.radius == radius &&
                                                     SamePosition(m.position, position);
                                          });
        m_Highlights.push_back({position, radius, area, found == m_Visible.end() ? NextId() : found->id, owner});
    }

    CScriptMarkers::tReleased CScriptMarkers::Release(uint64_t owner)
    {
        std::erase_if(m_Coronas, [owner](const auto& item) { return item.second.owner == owner; });
        tReleased result{m_Blips.Release(owner), m_Spheres.Release(owner)};
        for (int id : result.blips)
        {
            m_Destinations.erase(id);
            m_RadarPoints.erase(id);
            m_PedBlips.erase(id);
        }
        for (int id : result.spheres)
            m_NativePositions.erase(id);
        for (int id : m_AreaHandles.Release(owner))
            m_AreaSpheres.erase(id);
        std::erase_if(m_Highlights, [&](const auto& m) { return m.owner == owner; });
        return result;
    }

    const std::vector<CScriptMarkers::tCylinder>& CScriptMarkers::Collect(int area)
    {
        m_Visible.clear();
        auto submit = [&](tCylinder m)
        {
            if (m.area != area || !std::isfinite(m.position.x) || !std::isfinite(m.position.y) ||
                !std::isfinite(m.position.z) || !std::isfinite(m.radius) || m.radius <= 0.f ||
                HasNativeSphere(m.position))
                return;
            if (!std::ranges::any_of(m_Visible,
                                     [&](const auto& v) { return SamePosition(m.position, v.position); }))
                m_Visible.push_back(m);
        };
        for (const auto& [id, dest] : m_Destinations)
            if (dest.marker.checkpoint)
                submit(dest.marker);
        for (const auto& [id, m] : m_AreaSpheres)
            submit(m);
        for (auto m : m_Highlights)
        {
            // A 2D locate has no height. Prefer the matching scripted point to
            // a ground query that might find the roof above the objective.
            if (m.position.z <= -1000.f)
                for (const auto& [id, dest] : m_Destinations)
                    if (m.owner == dest.marker.owner && area == dest.marker.area &&
                        SamePosition(m.position, dest.marker.position))
                    {
                        m.position.z = dest.marker.position.z;
                        break;
                    }
            submit(m);
        }
        m_Highlights.clear();
        for (const auto& [id, dest] : m_Destinations)
            if (dest.enabled && !dest.hasSphere)
                submit(dest.marker);
        return m_Visible;
    }
} // namespace stories
