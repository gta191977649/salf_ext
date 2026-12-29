#pragma once
#include "Renderer/PipelineCommon.h"

namespace stories
{
    class CCustomBuildingRenderer : public CPipelineCommon
    {
    public:
        bool Render(IDirect3DDevice9* device, const tMesh& mesh, const CTimeCycle::Row& time);
    };
} // namespace stories
