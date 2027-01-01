#include "Scripts/ScriptMarkers.h"

namespace stories
{
    size_t CScriptMarkers::CountOwned(uint64_t owner) const
    {
        size_t count = 0;
        for (const auto* handles : {&m_Blips, &m_Spheres, &m_AreaHandles})
            for (const auto& entry : handles->Entries())
                count += entry.second == owner;
        for (const auto& entry : m_Coronas)
            count += entry.second.owner == owner;
        return count;
    }

    bool CScriptMarkers::tMapBlips::Add(int group, float x, float y)
    {
        // SLUS 0x1180A0 appends X and Y only, in collection order.
        if (unsigned(group) >= groups.size() || groups[group].size() >= Capacity ||
            !std::isfinite(x) || !std::isfinite(y))
            return false;
        groups[group].push_back({x, y});
        return true;
    }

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

    void CScriptMarkers::AddBlip(int id, uint64_t owner, const CVector* objective, int area,
                                 const CVector* position)
    {
        m_Blips.Register(id, owner);
        m_Styles[id] = {};
        m_Destinations.erase(id);
        m_RadarPoints.erase(id);
        m_PedBlips.erase(id);
        if (const auto* point = position ? position : objective)
            m_RadarPoints[id] = {*point, false};
        if (!objective)
            return;
        // BLIP_COORD on SA only draws on the radar. Use SA's contact point size
        // for mission destinations with no authored radius.
        m_Destinations[id] = {{*objective, 2.f, area, NextId(), owner}, 3, HasNativeSphere(*objective, &owner), {}};
    }

    void CScriptMarkers::AddLcsPoint(int id, uint64_t owner, CVector point, int area, eLcsPoint type)
    {
        // Resident contacts can be registered during an interior save restore.
        // Resolve LCS ground heights only once exterior collision is streamed.
        const auto radar = point;
        if (point.z <= -100.f)
            point.z = -1000.f;
        AddBlip(id, owner, &point, type == eLcsPoint::Contact ? 0 : area, &radar);
        m_Destinations.at(id).lcsPoint = type;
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

    bool CScriptMarkers::DrawRing(uint64_t owner, int area, CVector position, CVector target, float radius,
                                  std::array<u8, 3> colour)
    {
        const auto delta = target - position;
        const float length = delta.GetLength();
        if (!std::isfinite(length) || !(radius > 0.f) || !std::isfinite(radius))
            return false;
        // Unlike a coordinate blip, a ring expires if the script stops drawing it.
        const auto previous = std::ranges::find_if(m_Visible, [&](const auto& marker)
        {
            return marker.ring && marker.owner == owner && marker.area == area &&
                   SamePosition(marker.position, position);
        });
        const u32 id = previous == m_Visible.end() ? NextId() : previous->id;
        auto& marker = m_Highlights.emplace_back(tCylinder{position, radius, area, id, owner});
        marker.ring = true;
        marker.colour = colour;
        marker.direction = length > .001f ? delta * (1.f / length) : CVector{0.f, 0.f, 1.f};
        return true;
    }

    CScriptMarkers::tCylinder& CScriptMarkers::Checkpoint(uint64_t owner, int area, CVector position)
    {
        // Coordinate blips own the race markers. Unassociated debug draws last a tick.
        for (auto& [id, dest] : m_Destinations)
        {
            auto& marker = dest.marker;
            if (dest.lcsPoint != eLcsPoint::Contact && marker.owner == owner && marker.area == area &&
                SamePosition(marker.position, position))
                return marker;
        }
        for (auto& marker : m_Highlights)
            if (!marker.ring && marker.owner == owner && marker.area == area && SamePosition(marker.position, position))
                return marker;
        const auto previous = std::ranges::find_if(m_Visible,
                                                   [&](const auto& marker)
                                                   {
                                                       return marker.checkpoint && marker.owner == owner &&
                                                              marker.area == area &&
                                                              SamePosition(marker.position, position);
                                                   });
        const auto id = previous == m_Visible.end() ? NextId() : previous->id;
        return m_Highlights.emplace_back(tCylinder{position, 0.f, area, id, owner});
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

    CScriptMarkers::tBlipStyle& CScriptMarkers::BlipStyle(int id)
    {
        return m_Styles.at(id);
    }

    u32 CScriptMarkers::tBlipStyle::Resolve(bool vcs, u32 textBlue) const
    {
        // US VCS 0x116928 and LCS 0x119AA0. SA shares the basic indices
        // but uses 5..7 as aliases and treats 8 as a destination.
        const auto index = u32(colour.value());
        switch (index)
        {
        case 2:
            // SA trace 2 is light blue. Match the ~b~ text style exactly.
            return bright ? textBlue : 0x00007fffu;
        case 5:
            return vcs ? (bright ? 0xffa5c9ffu : 0x6e103cffu) : (bright ? 0xff00ffffu : 0x7f007fffu);
        case 6:
            return vcs ? (bright ? 0x1effffffu : 0x005858ffu) : (bright ? 0x00ffffffu : 0x007f7fffu);
        case 7:
            return vcs ? 0x6e103cffu : 0x7f007fffu;
        default:
            return index;
        }
    }

    bool CScriptMarkers::IsEnemyTarget(int ped, uint64_t owner, bool attackingPlayer) const
    {
        bool marked = false, visible = false;
        for (const auto& [id, blip] : m_PedBlips)
        {
            if (blip.ped != ped)
                continue;
            // VCS character blips start red. A friendly or unrelated marker takes precedence.
            if (m_Styles.at(id).colour.value_or(0) != 0 || m_Blips.Entries().at(id) != owner)
                return false;
            marked = true;
            visible |= blip.visible;
        }
        return marked ? visible : attackingPlayer;
    }

    int CScriptMarkers::SetDisplay(int id, int display)
    {
        if (auto it = m_PedBlips.find(id); it != m_PedBlips.end())
            it->second.visible = display != 0;
        if (auto it = m_Destinations.find(id); it != m_Destinations.end())
        {
            it->second.display = display;
            // SA uses its own mission flag. Only let it draw the radar half of LCS contacts.
            if (it->second.lcsPoint == eLcsPoint::Contact)
                return m_bOnMission ? 0 : display & 2;
        }
        return display;
    }

    std::vector<int> CScriptMarkers::SetOnMission(bool onMission)
    {
        // LCS keeps contact handles alive. Only the radar bit needs a native
        // update on a transition, and the script may change it while hidden.
        std::vector<int> changed;
        if (std::exchange(m_bOnMission, onMission) != onMission)
            for (const auto& [id, dest] : m_Destinations)
                if (dest.lcsPoint == eLcsPoint::Contact && (dest.display & 2))
                    changed.push_back(id);
        return changed;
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
        m_Styles.erase(id);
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
        auto it = m_NativePositions.find(id);
        if (it == m_NativePositions.end())
            return false;
        // Removing an explicit sphere must not reveal a duplicate locate from this tick.
        const auto owner = m_Spheres.Entries().at(id);
        std::erase_if(
            m_Highlights, [&](const auto& marker)
            { return marker.owner == owner && !marker.checkpoint && !marker.ring &&
                       SamePosition(marker.position, it->second); });
        m_NativePositions.erase(it);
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

    void CScriptMarkers::BeginFrame()
    {
        m_Highlights.clear();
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
            m_Styles.erase(id);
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
        // LCS BLIP_COORD anchors explicit race markers and height lookups only.
        // The actual locate volume can be offset from the radar icon.
        for (const auto& [id, dest] : m_Destinations)
            if ((dest.display & 1) && !dest.hasSphere && dest.lcsPoint != eLcsPoint::Coordinate &&
                !(m_bOnMission && dest.lcsPoint == eLcsPoint::Contact))
                submit(dest.marker);
        return m_Visible;
    }
} // namespace stories
