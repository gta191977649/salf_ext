#include "Renderer/CustomBuildingRenderer.h"
#include "Shader/BuildingShaders.h"

namespace stories
{
    bool CCustomBuildingRenderer::Render(IDirect3DDevice9* device, const tMesh& mesh, const CTimeCycle::Row& time)
    {
        tTransform transform{};
        tPixel pixel{};
        if (!Open(device, shaders::BuildingVS, shaders::BuildingPS) || !Prepare(mesh, transform, pixel))
            return false;

        // PS2 sector setup 0x23EE10. Trails uses AmbBL for the additive term.
        // The EE truncates before 0x1CECE8 and 0x1CED88 scale the light inputs.
        tVector constants[3]{};
        for (unsigned i = 0; i < 4; ++i)
            constants[0][i] = mesh.colour[i];
        for (unsigned i = 0; i < 3; ++i)
        {
            constants[1][i] = std::floor(std::clamp(time[i], 0.f, 255.f)) * (1.f / 255.f) * (255.f / 248.f);
            constants[2][i] = std::floor(std::clamp(time[6 + i], 0.f, 255.f)) * .5f;
        }
        return Draw(mesh, transform, constants, std::size(constants), pixel, eAlphaMode::DualPass);
    }
} // namespace stories
