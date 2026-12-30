#pragma once
namespace stories::host
{
    void InstallBuildingRender();
    void SetBuildingDayNight(bool enable, bool saTimecycle = false);
    bool CheckBuildingDayNight();
    void CloseBuildingRender();
} // namespace stories::host
