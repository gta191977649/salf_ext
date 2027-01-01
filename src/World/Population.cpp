#include "World/Population.h"
#include "World/World.h"

namespace stories
{
    void CPopulation::Process(CWorld& world, CVector centre)
    {
        auto& engine = world.m_ScriptEngine;
        engine.ExecuteCommand(sa::COMMAND_GET_TIME_OF_DAY, sa::tScriptOutput{0}, sa::tScriptOutput{1});
        const int hour = engine.GetResult();
        const auto& paths = world.m_PathFind;
        if (!paths.HasTrafficData() && paths.m_PedGroups.empty())
            return;
        auto info = world.m_Zones.PopulationAt(centre, hour);
        // SLUS 0x2B1D54 selects a gang by ped type. Override the pedestrian
        // cumulative weights only, without editing the zone or car records.
        if (m_nForcedPedType >= 7)
        {
            info[34] = 0;
            for (int i = 0; i < 9; ++i)
                info[25 + i] = i < m_nForcedPedType - 7 ? 0 : 1000;
        }
        sa::CTraffic::Gangs gangs{};
        for (unsigned i = 0; i < gangs.size(); ++i)
        {
            const auto& src = world.m_Zones.m_Gangs[i];
            auto& dest = gangs[i];
            for (unsigned j = 0; j < 2; ++j)
            {
                const auto model = world.m_ModelInfo.GetModelId(src.model[j]);
                dest.peds[j] = model > 0 && world.m_ModelInfo.IsStoryPed(model) ? model : -1;
            }
            const auto car = world.m_ModelInfo.GetModelId(src.car);
            dest.car = world.m_ModelInfo.m_Vehicles.contains(car) ? car : -1;
        }
        m_Traffic.SyncClosures(paths, paths.HasTrafficData() && world.m_Zones.m_bGenerateBoats);
        m_Traffic.Configure(paths, info, gangs, world.m_ModelInfo, m_fPedDensity, m_fCarDensity);
    }

    void CPopulation::Clear()
    {
        m_Traffic.Suspend();
    }

    int CPopulation::ScriptType(int handle)
    {
        auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(handle);
        if (!ped)
            return -1;
        const auto type = *reinterpret_cast<const int*>(ped + sa::addr::PedTypeOffset);
        return type >= 18 ? type - 2 : type;
    }

    int CPopulation::FindCar(CWorld& world, float x1, float y1, float x2, float y2, int model, bool alive)
    {
        // The no-save alive variant may need to skip the destroyed first match.
        using namespace sa::addr;
        auto pool = *reinterpret_cast<u8**>(VehiclePool);
        if (!pool)
            return -1;
        auto flags = *reinterpret_cast<const u8**>(pool + PoolFlags);
        for (int i = *reinterpret_cast<const int*>(pool + PoolCapacity) - 1; i >= 0; --i)
        {
            if (flags[i] & 0x80)
                continue;
            const int handle = (i << 8) | flags[i];
            auto car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
            if (!car || car[VehicleCreatedBy] != 1 ||
                (model >= 0 && model != *reinterpret_cast<uint16_t*>(car + EntityModelOffset)) ||
                (alive && world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, handle)))
                continue;
            const auto p = world.GetPosition(handle, true);
            if (p.x >= std::min(x1, x2) && p.x <= std::max(x1, x2) &&
                p.y >= std::min(y1, y2) && p.y <= std::max(y1, y2))
                return handle;
        }
        return -1;
    }
}
