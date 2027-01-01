#pragma once
namespace stories::host
{
    void InstallBuildingRender();
    bool BindBreakable(unsigned char* object);
    bool CraneTip(unsigned char* entity, float& reach, float& height);
    void SetBuildingDayNight(bool enable, bool saTimecycle = false);
    bool CheckBuildingDayNight();
    void CloseBuildingRender();
} // namespace stories::host
