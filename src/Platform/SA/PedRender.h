#pragma once

namespace stories::host
{
    void ResolvePedPose(void* ped, void* clump, bool firstAttachment);
    bool StartPedFadeIn(int handle);
    void InstallPedRender();
} // namespace stories::host
