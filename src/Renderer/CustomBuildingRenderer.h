#pragma once
#include "Renderer/PipelineCommon.h"
#include "Renderer/GraphicsSettings.h"

namespace stories
{
    struct tBuildingSampler;
    // Scope the PS2 filter and wrapping to one LCS material. RenderWare
    // retains the sampler state it cached when binding the texture.
    class CBuildingFilter
    {
    public:
        CBuildingFilter(IDirect3DDevice9* device, const tBuildingSampler& sampler);
        ~CBuildingFilter();
        CBuildingFilter(const CBuildingFilter&) = delete;
        CBuildingFilter& operator=(const CBuildingFilter&) = delete;
        bool Ready() const { return m_bReady; }

    private:
        IDirect3DDevice9* m_pDevice;
        struct tState
        {
            D3DSAMPLERSTATETYPE type;
            DWORD value;
        };
        std::array<tState, 7> m_Saved;
        unsigned m_nChanged = 0;
        bool m_bReady = false;
        void Restore();
    };

    class CCustomBuildingRenderer : public CPipelineCommon
    {
    public:
        bool Render(IDirect3DDevice9* device, const tMesh& mesh, const CTimeCycle::Row& time,
                    eVisualStyle pipe = eVisualStyle::VcsPS2, const tBuildingSampler* sampler = nullptr,
                    bool trails = true, float daylight = 0.f);
    };
} // namespace stories
