#pragma once
#include "Renderer/TimeCycle.h"
#include "Renderer/GraphicsSettings.h"
#include <windows.h>
#include <d3d9.h>
#include <wrl/client.h>

namespace stories
{
    // One set of default-pool resources per Stories session, released before D3D9 Reset.
    class CPostEffects
    {
    public:
        CPostEffects() = default;
        CPostEffects(const CPostEffects&) = delete;
        CPostEffects& operator=(const CPostEffects&) = delete;
        void Close();
        void ClearHistory();
        bool RenderTrails(IDirect3DDevice9* device, unsigned timeMs, int area, bool cutscene);
        static bool DrawSecurityCamera(IDirect3DDevice9* device, unsigned timeMs);
        bool GradeDisplay(IDirect3DDevice9* device);
        bool Render(IDirect3DDevice9* device, const CTimeCycle::Row& colours, unsigned timeMs, int area,
                    bool cutscene, eStory story, const tGraphicsOptions& graphics);
        unsigned FramesRendered() const;

    private:
        struct tRaster
        {
            Microsoft::WRL::ComPtr<IDirect3DTexture9> m_Texture;
            Microsoft::WRL::ComPtr<IDirect3DSurface9> m_Surface;
            bool Create(IDirect3DDevice9* device, unsigned width, unsigned height);
        };

        enum class ePass
        {
            Threshold,
            Filter,
            Add,
            Snapshot,
            Colour,
            Copy,
            GradeDisplay,
            Count
        };
        IDirect3DDevice9* m_pDevice = nullptr;
        Microsoft::WRL::ComPtr<IDirect3DPixelShader9> m_aShaders[unsigned(ePass::Count)];
        tRaster m_Scene, m_ColourCopy, m_aLight[2], m_aFrames[2];
        unsigned m_nWidth = 0, m_nHeight = 0, m_nCurrent = 0, m_nFrames = 0, m_nLastTime = 0;
        int m_nLastArea = 0;
        bool m_bHistory = false, m_bCutscene = false;

        bool Open(IDirect3DDevice9* device, const D3DSURFACE_DESC& desc);
        static bool SetStates(IDirect3DDevice9* device);
        bool Draw(IDirect3DSurface9* target, ePass pass, const tRaster& source, const tRaster* copy = nullptr,
                  const tRaster* previous = nullptr);
        bool Radiosity(int limit, int intensity);
        bool BlurOverlay(IDirect3DSurface9* target, const CTimeCycle::Row& colours,
                         eStory story, const tGraphicsOptions& graphics, bool history);
    };
} // namespace stories
