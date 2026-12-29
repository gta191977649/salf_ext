#include "Platform/SA/VehicleRender.h"
#include "Core/Game.h"
#include "Platform/SA/MeshRender.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Renderer/CarFXRenderer.h"

namespace stories::host
{
    namespace
    {
        using namespace mesh;
        // SA 1.0 US, inside CCustomCarEnvMapPipeline::CustomPipeRenderCB.
        // The unlit black pass has its own draw call and stays in RenderWare.
        constexpr uintptr_t CarMeshCall = 0x5D9EEB;
        constexpr uintptr_t GetEffects = 0x812140, GetEnvMapCoefficient = 0x8127E0;
        constexpr uintptr_t InitCoefficientCall = 0x4C8899, UpdateCoefficientCall = 0x4C88E0;
        constexpr uintptr_t SetEnvMapCoefficient = 0x812680;
        constexpr u32 EnvMap = 2;

        using SetCoefficientFn = tMaterial*(__cdecl*)(tMaterial*, float);
        SetCoefficientFn initCoefficient, updateCoefficient;
        DrawFn drawMesh;
        CCarFXRenderer renderer;
        bool reportedDraw, reportedCapture, reportedReflection;

        // CVehicleModelInfo overwrites MatFX with 0.25 at instantiation and
        // later with SA's per-vehicle light level. VCS stores an individual
        // coefficient per material, including zero for some materials.
        template <SetCoefficientFn& Original>
        tMaterial* __cdecl SetCoefficient(tMaterial* material, float coefficient)
        {
            return selected && booted ? material : Original(material, coefficient);
        }

        bool Render(tHeader* header, tInstance* instance, u32 flags, void* texture)
        {
            // Preserve custom declarations, prelighting and SA's emissive lights.
            if ((flags & (Normals | Light | Prelit)) != (Normals | Light) || !(flags & Textured) ||
                instance->vertexAlpha || instance->vertexShader || !Active())
                return false;
            auto* material = instance->material;
            if (material->ambient > 1.f || !material->colour[3])
                return false;
            // SA masks unapplied remap markers in its temporary material colour.
            constexpr u32 markers[] = {0xAF00FF, 0xFF3C, 0x3CFF, 0xAFFF, 0xFFB9, 0xC8FF00, 0xFF00FF, 0xFFFF00};
            for (u32 marker : markers)
                if ((std::bit_cast<u32>(material->colour) & 0xFFFFFF) == marker)
                    return false;

            float reflection = 0.f;
            if (reinterpret_cast<u32(__cdecl*)(tMaterial*)>(GetEffects)(material) == EnvMap)
                reflection = reinterpret_cast<float(__cdecl*)(tMaterial*)>(GetEnvMapCoefficient)(material);
            auto mesh = Bind(header, instance, texture);
            mesh.reflection = reflection;
            if (!renderer.Render(Device(), mesh, Current()->m_pWorld->m_Weather.m_Current))
                return false;
            if (!reportedDraw)
            {
                LogLine("VEHICLE_RENDER lighting=GS textured=%d", mesh.textured);
                reportedDraw = true;
            }
            if (!reportedReflection && reportedCapture && reflection > 0.f)
            {
                LogLine("VEHICLE_RENDER MatFX=env coefficient=%f", reflection);
                reportedReflection = true;
            }
            return true;
        }

        void __cdecl Draw(tHeader* header, tInstance* instance, u32 flags, void* texture)
        {
            if (!Render(header, instance, flags, texture))
                drawMesh(header, instance, flags, texture);
        }
    } // namespace

    void InstallVehicleRender()
    {
        drawMesh = reinterpret_cast<DrawFn>(OriginalCall(CarMeshCall, MeshDraw));
        initCoefficient =
            reinterpret_cast<SetCoefficientFn>(OriginalCall(InitCoefficientCall, SetEnvMapCoefficient));
        updateCoefficient =
            reinterpret_cast<SetCoefficientFn>(OriginalCall(UpdateCoefficientCall, SetEnvMapCoefficient));
        Branch(CarMeshCall, uintptr_t(&Draw), 0xE8);
        Branch(InitCoefficientCall, uintptr_t(&SetCoefficient<initCoefficient>), 0xE8);
        Branch(UpdateCoefficientCall, uintptr_t(&SetCoefficient<updateCoefficient>), 0xE8);
    }

    void CaptureVehicleReflection()
    {
        if (mesh::Active() && renderer.Capture(mesh::Device()) && !reportedCapture)
        {
            LogLine("VEHICLE_RENDER reflection=128x128");
            reportedCapture = true;
        }
    }

    void CloseVehicleRender()
    {
        renderer.Close();
        reportedDraw = reportedCapture = reportedReflection = false;
    }
} // namespace stories::host
