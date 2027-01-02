#pragma once

namespace stories::host
{
    // Preserve the caller's RenderWare state across one two-sided skin draw.
    class CPedCullMode
    {
    public:
        CPedCullMode();
        ~CPedCullMode();
        CPedCullMode(const CPedCullMode&) = delete;
        CPedCullMode& operator=(const CPedCullMode&) = delete;

    private:
        unsigned m_nPrevious = 0;
        int(__cdecl* m_Set)(int, unsigned) = nullptr;
    };
    void ResolvePedPose(void* ped, void* clump, bool force, bool keysCurrent = false);
    bool StartPedFadeIn(int handle);
    void InstallPedRender();
} // namespace stories::host
