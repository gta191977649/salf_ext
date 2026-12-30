#pragma once
#include "Renderer/PipelineCommon.h"
#include "Renderer/GraphicsSettings.h"

namespace stories
{
    class CCarFXRenderer : public CPipelineCommon
    {
    public:
        bool Render(IDirect3DDevice9* device, const tMesh& mesh, const CTimeCycle::Row& time,
                    const tGraphicsOptions& graphics = {});
        bool Capture(IDirect3DDevice9* device);
        void Close();
        static float ReflectionAlpha(float coefficient);

    private:
        Microsoft::WRL::ComPtr<IDirect3DTexture9> m_Reflection;
        Microsoft::WRL::ComPtr<IDirect3DSurface9> m_Resolve;
        bool m_bCaptured = false;
        bool Open(IDirect3DDevice9* device);
    };
} // namespace stories
