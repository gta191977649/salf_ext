#include "World/FerrisWheel.h"
#include "World/World.h"
#include <numbers>

namespace stories
{
    namespace
    {
        // GAME.DTZ resident model indices +0x132 and +0x134, SLUS-21590.
        constexpr int wheel = 5499, gondola = 7069;
        constexpr float circle = 2.f * std::numbers::pi_v<float>;
        constexpr float spacing = circle / 12.f;
    }

    CFerrisWheel::CFerrisWheel()
    {
        m_Cabins.fill(-1);
    }

    bool CFerrisWheel::FindHub(int model)
    {
        // Like 0x176310, resolve the hub from the loaded map. Do not retain
        // a pointer into the pool across an area change or a reload.
        auto pool = *reinterpret_cast<u8**>(sa::addr::BuildingPool);
        if (!pool || model < 0)
            return false;
        const auto base = *reinterpret_cast<const u8**>(pool);
        const auto flags = *reinterpret_cast<const u8**>(pool + 4);
        const int count = *reinterpret_cast<const int*>(pool + 8);
        if (!base || !flags || count <= 0 || count >= 500000)
            return false;
        for (int i = 0; i < count; ++i)
        {
            const auto item = base + i * 0x38;
            if ((flags[i] & 128) || item[0x2f] || *reinterpret_cast<const uint16_t*>(item + sa::addr::EntityModelOffset) != model)
                continue;
            const auto matrix = *reinterpret_cast<const u8* const*>(item + 0x14);
            std::memcpy(&m_Centre, matrix ? matrix + 0x30 : item + 4, sizeof(m_Centre));
            return true;
        }
        return false;
    }

    CVector CFerrisWheel::GetPosition(unsigned index) const
    {
        // SLUS 0x175F84 rotates the 23 metre radius in the YZ plane.
        const float a = m_fAngle + float(index) * spacing;
        return m_Centre + CVector{0.f, 23.f * std::sin(a), 23.f * std::cos(a)};
    }

    void CFerrisWheel::RequestStop()
    {
        if (!m_bStop)
        {
            m_bStop = true;
            m_fStopDistance = spacing - std::fmod(m_fAngle, spacing);
            if (m_fStopDistance < spacing * .25f)
                m_fStopDistance += spacing;
        }
    }

    void CFerrisWheel::Resume()
    {
        m_bStop = false;
    }

    int CFerrisWheel::GetCabin(CWorld& world, int index) const
    {
        if (unsigned(index) >= m_Cabins.size())
            return -1;
        const int handle = m_Cabins[index];
        return handle >= 0 && world.IsObjectValid(handle) ? handle : -1;
    }

    void CFerrisWheel::Remove(CWorld& world)
    {
        for (int& ref : m_Cabins)
        {
            if (ref < 0)
                continue;
            if (world.IsObjectValid(ref))
                world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_OBJECT, ref);
            world.m_Objects.m_Objects.Remove(ref);
            world.m_Objects.m_State.erase(ref);
            ref = -1;
        }
        if (m_nModel >= 0)
        {
            world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, m_nModel);
            world.m_Scripts.m_Log << "WHEEL released model=" << m_nModel << "\n";
            m_nModel = -1;
        }
    }

    void CFerrisWheel::Process(CWorld& world, CVector observer, unsigned dt)
    {
        if (!m_bLocated)
        {
            if (m_nRetry > dt)
            {
                m_nRetry -= dt;
                return;
            }
            m_nRetry = 1000;
            m_bLocated = FindHub(world.m_ModelInfo.GetModelId(wheel));
            if (!m_bLocated)
                return;
        }
        // 0x17578C accelerates in radians per second. The braking window
        // ends at the next boarding position. Integrate with the game clock.
        const float seconds = float(dt) * .001f;
        m_fSpeed = std::min(.05f, m_fSpeed + .01f * seconds);
        if (m_bStop)
        {
            m_fSpeed = std::min(m_fSpeed, .05f * std::sin(std::min(1.f, m_fStopDistance / (spacing * .25f))));
            if (m_fSpeed < .003f || m_fSpeed * seconds >= m_fStopDistance)
            {
                m_fAngle += m_fStopDistance;
                m_fStopDistance = m_fSpeed = 0.f;
            }
            else
                m_fStopDistance -= m_fSpeed * seconds;
        }
        m_fAngle = std::fmod(m_fAngle + m_fSpeed * seconds, circle);
        const float distance = (m_Centre - observer).GetLength();
        if (!world.CanSeeOutside() || distance > 300.f)
        {
            if (m_nModel >= 0)
                Remove(world);
            return;
        }
        auto& engine = world.m_ScriptEngine;
        if (m_nModel < 0)
        {
            if (distance >= 275.f)
                return;
            m_nModel = world.m_ModelInfo.GetModelId(gondola);
            if (m_nModel < 0)
                return;
            engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, m_nModel);
        }
        if (!engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, m_nModel))
            return;
        for (unsigned i = 0; i < m_Cabins.size(); ++i)
        {
            const auto p = GetPosition(i);
            int& id = m_Cabins[i];
            if (id < 0)
            {
                engine.ExecuteCommand(sa::COMMAND_CREATE_OBJECT_NO_OFFSET, m_nModel, p.x, p.y, p.z, sa::tScriptOutput{0});
                id = engine.GetResult();
                if (id < 0)
                    continue;
                world.m_Objects.m_Objects.Register(id, 0);
                engine.ExecuteCommand(sa::COMMAND_FREEZE_OBJECT_POSITION, id, 1);
                engine.ExecuteCommand(sa::COMMAND_SET_OBJECT_HEADING, id, 180.f);
                world.m_Scripts.m_Log << "WHEEL cabin=" << i << " handle=" << id << "\n";
            }
            else if (world.IsObjectValid(id))
                engine.ExecuteCommand(sa::COMMAND_SET_OBJECT_COORDINATES, id, p.x, p.y, p.z);
            else
            {
                world.m_Objects.m_Objects.Remove(id);
                world.m_Objects.m_State.erase(id);
                id = -1;
            }
        }
    }
} // namespace stories
