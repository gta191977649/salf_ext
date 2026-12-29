#include "Platform/SA/BuildingRender.h"
#include "Platform/SA/MeshRender.h"
#include "Platform/SA/Host.h"
#include "Core/Game.h"
#include "Renderer/CustomBuildingRenderer.h"

namespace stories::host
{
    namespace
    {
        using namespace mesh;
        // SA 1.0 US checks the pipeline before replacing the DFF's named frame.
        constexpr uintptr_t CheckAtomic = 0x4C43CD, IsBuilding = 0x5D7F40, FrameNodeName = 0x72FB30;
        constexpr uintptr_t BuildingMeshCall = 0x5D7A41;
        using CheckFn = int(__cdecl*)(uintptr_t);
        CheckFn checkAtomic;
        DrawFn drawMesh;
        CCustomBuildingRenderer renderer;
        bool reported;

        int __cdecl IsBuildingAtomic(uintptr_t atomic)
        {
            const int attached = checkAtomic(atomic);
            if (attached || !selected)
                return attached;

            // Converted VCS world clumps carry a single prelit UV set and no
            // pipeline extension. Let SA attach its normal building instancer.
            const auto geometry = *reinterpret_cast<const uintptr_t*>(atomic + 0x18);
            const auto frame = *reinterpret_cast<const uintptr_t*>(atomic + 4);
            if (!geometry || !frame || (*reinterpret_cast<const u32*>(geometry + 8) & 0xFF) != 0x4E)
                return false;
            const auto node = reinterpret_cast<const char*(__cdecl*)(uintptr_t)>(FrameNodeName)(frame);
            if (!node)
                return false;
            const std::string_view name(node, strnlen(node, 24));
            if (!(name.starts_with("vcw") || name.starts_with("vca") || name.starts_with("vco") ||
                  name.starts_with("bx")))
                return false;
            return !activeMods.contains(std::string(name) + ".dff");
        }

        void __cdecl Draw(tHeader* header, tInstance* instance, u32 flags, void* texture)
        {
            // Keep the host's environment, custom shader and non-sector paths.
            const auto& mat = *instance->material;
            if ((flags & (Prelit | Normals | Textured)) == (Prelit | 4) && !instance->vertexShader &&
                mat.specular == 0.f && mat.ambient == 1.f && mat.diffuse == 1.f && Active())
            {
                const auto& row = Current()->m_pWorld->m_Weather.m_Current;
                if (renderer.Render(Device(), Bind(header, instance, texture), row))
                {
                    if (!reported)
                    {
                        LogLine("BUILDING_RENDER flags=%x textured=%d Amb=%.1f,%.1f,%.1f AmbBL=%.1f,%.1f,%.1f",
                                flags, texture != nullptr, row[0], row[1], row[2], row[6], row[7], row[8]);
                        reported = true;
                    }
                    return;
                }
            }
            drawMesh(header, instance, flags, texture);
        }
    } // namespace

    void InstallBuildingRender()
    {
        checkAtomic = reinterpret_cast<CheckFn>(OriginalCall(CheckAtomic, IsBuilding));
        drawMesh = reinterpret_cast<DrawFn>(OriginalCall(BuildingMeshCall, MeshDraw));
        Branch(CheckAtomic, uintptr_t(&IsBuildingAtomic), 0xE8);
        Branch(BuildingMeshCall, uintptr_t(&Draw), 0xE8);
    }

    void CloseBuildingRender()
    {
        renderer.Close();
        reported = false;
    }
} // namespace stories::host
