#include "Platform/SA/VehicleRender.h"
#include "Core/Game.h"
#include "Platform/SA/MeshRender.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/VehicleFeatures.h"
#include "Renderer/CarFXRenderer.h"
#include "Renderer/Coronas.h"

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

        // SA 1.0 US DoHeadLightEffect (line and glow) and DoTailLightEffect.
        // Their IDs count pairs from the vehicle address, with the right lamp last.
        constexpr uintptr_t LampCalls[] = {0x6E0D01, 0x6E0DF7, 0x6E1A2D};
        using LampFn = void(__cdecl*)(u32, u8*, u8, u8, u8, u8, const CVector&, float, float, u8, u8,
                                      u8, u8, u8, float, bool, float, bool, float, bool, bool);
        LampFn registerLamp[3];

        bool StoriesCarLights(const u8* car)
        {
            using namespace sa::addr;
            const auto model = *reinterpret_cast<const uint16_t*>(car + EntityModelOffset);
            return model != sa::CVehicleFeatures::Role(model) && *reinterpret_cast<const int*>(car + VehicleSubType) == 0 &&
                   Active() && Current()->m_pWorld->m_Weather.m_Graphics.m_Vehicles != eVehiclePipe::SaPC;
        }

        // SA 1.0 US DoVehicleLights asks for LIGHT_REAR_LEFT (3) on both sides.
        constexpr uintptr_t RightRearCall = 0x6E1D56;
        using LightStatusFn = int(__thiscall*)(u8*, int);
        LightStatusFn lightStatus;
        int __fastcall RightRearStatus(u8* damage, void*, int light)
        {
            return lightStatus(damage, StoriesCarLights(damage - sa::addr::DamageManager) ? 2 : light);
        }

        // SLUS-21423 0x258008 and SLUS-21590 near 0x27C600 keep six projected
        // positions and the colour at each position, independently per lamp.
        struct tLampPoint
        {
            float x, y;
            u8 red, green, blue;
            bool valid;
        };

        struct tLampStreak
        {
            std::array<tLampPoint, 6> points{};
            CVector position;
            float stretch{}, radius{}, coreRadius{};
            u32 checked{};
            bool visible{}, pending{};
        };
        std::map<u32, tLampStreak> streaks;

        // SA projects a square for every texture. Both PS2 games stretch
        // "streek" horizontally according to the vehicle's viewing angle.
        using SpriteFn = void(__cdecl*)(CVector, float, float, u8, u8, u8, int16_t, float, float, u8);
        constexpr uintptr_t SpriteCall = 0x6FB2E6;
        SpriteFn sprite;

        extern "C" __attribute__((used, regparm(1))) void
        StoriesLampSprite(const tRegisteredCorona* light, CVector pos, float width, float height, u8 red, u8 green,
                          u8 blue, int16_t intensity, float reciprocal, float rotation, u8 alpha)
        {
            if (!streaks.empty() && mesh::Active())
            {
                const auto& textures = Current()->m_pWorld->m_apCoronaTextures;
                const bool core = light->texture == textures[4];
                const auto it = streaks.find(light->id - (core ? 4 : 0));
                if ((core || light->texture == textures[8]) && it != streaks.end() && it->second.pending)
                {
                    const auto& lamp = it->second;
                    const auto lens = CCoronas::SkyProjection();
                    // SA passes 20/z in the reciprocal slot at 0x6FB277.
                    // PS2 uses 1/z for projection and 20/z for core rotation.
                    reciprocal = 1.f / pos.z;
                    const float fog = 1.f + *reinterpret_cast<const float*>(sa::addr::Foggyness) *
                                                std::min(1.f, pos.z / 40.f);
                    const float scale = (core ? lamp.coreRadius : lamp.radius) * reciprocal;
                    width = lens.x * scale * (core ? fog : .5f + lamp.stretch);
                    height = lens.y * scale * fog * (core ? 1.f : std::max(.15f, .35f - lamp.stretch * .06f));
                    rotation = core ? 20.f * reciprocal : 0.f;
                    // PS2 applies the depth bias after deriving the sprite size.
                    pos.z = std::max(.1f, pos.z - 1.5f);
                }
            }
            sprite(pos, width, height, red, green, blue, intensity, reciprocal, rotation, alpha);
        }

        __attribute__((naked)) void OnLampSprite()
        {
            // SA 1.0 US keeps EDI at CRegisteredCorona + 0x38.
            __asm__("leal -0x38(%edi), %eax\n"
                    "jmp _StoriesLampSprite");
        }

        void RegisterLamp(u32 id, u8* car, CVector pos, bool rear, bool emitting, float lod)
        {
            using namespace sa::addr;
            auto& world = *Current()->m_pWorld;
            const auto& textures = world.m_apCoronaTextures;
            const bool vcs = world.m_Weather.m_Graphics.m_Vehicles == eVehiclePipe::VCS;
            const auto* matrix = *reinterpret_cast<const u8* const*>(car + PlaceableMatrix);
            const auto axis = [matrix](unsigned i) { return *reinterpret_cast<const CVector*>(matrix + 16 * i); };
            const auto origin = axis(3), forward = axis(1);
            const auto view = origin - CCoronas::CameraPosition();
            const float distance = view.GetLength();
            if (distance <= 0.f)
                return;
            const float dot = std::clamp((view.x * forward.x + view.y * forward.y + view.z * forward.z) /
                                             distance, -1.f, 1.f);
            u8 red, green, blue;
            const float spriteSize = world.m_Weather.m_Current[28];
            float size, range = 50.f * lod, coreSize = 0.f;
            if (rear)
            {
                // The unlit daytime pair only comes on for braking or reverse.
                const auto* pedals = reinterpret_cast<const float*>(car + VehiclePedals);
                const bool reverse = pedals[0] < 0.f;
                const bool bright = reverse || pedals[1] > 0.f;
                const bool on = (car[VehicleControlFlags] & 0x40) || (emitting && pedals[1] <= 0.f);
                if (!on && (!bright || dot <= 0.f))
                    return;
                const float intensity = .4f * (1.f + dot) + (bright ? .4f : 0.f);
                size = on ? .5f * (1.f + dot) + (bright ? .3f : 0.f) : 1.2f;
                red = on ? u8(128.f * intensity) : 120;
                green = blue = reverse ? red : 0;
            }
            else
            {
                // VCS uses half-size headlight sprites with a longer draw distance.
                const bool halogen = (*reinterpret_cast<const u32*>(car + VehicleHandlingFlags) & 0x400000) != 0;
                if (dot < -.97f && distance < (vcs ? 50.f : 30.f))
                {
                    const u8 core = halogen ? 150 : 160;
                    coreSize = (vcs ? .3f : 1.2f) * spriteSize;
                    CCoronas::RegisterScriptLight(id + 4, pos, coreSize, textures[4], 0, core, core,
                                                  halogen ? 195 : 140, 255, (vcs ? 90.f : 45.f) * lod, car);
                }
                const float intensity = .3f - .5f * dot;
                red = green = u8((halogen ? 190.f : 210.f) * intensity);
                blue = u8((halogen ? 255.f : 195.f) * intensity);
                size = (1.f - dot) * (vcs ? .5f : 1.f);
                if (vcs)
                    range *= 2.f;
            }
            if (distance >= range)
                return;
            size *= spriteSize;
            CCoronas::RegisterScriptLight(id, pos, size, textures[8], 0, red, green, blue, 255, range, car);
            auto& streak = streaks[id];
            streak.radius = size;
            streak.coreRadius = coreSize;
            float facing = 1.f - std::acos(dot) * .63661975f;
            facing *= facing;
            facing *= facing;
            streak.stretch = 6.f * facing * facing;
            if (!streak.pending)
                std::move_backward(streak.points.begin(), streak.points.end() - 1, streak.points.end());
            streak.position = origin + axis(0) * pos.x + forward * pos.y + axis(2) * pos.z;
            streak.points[0] = {0, 0, red, green, blue, false};
            streak.pending = true;
        }

        template <unsigned Pass>
        void __cdecl VehicleLamp(u32 id, u8* car, u8 red, u8 green, u8 blue, u8 alpha, const CVector& offset,
                                 float size, float range, u8 texture, u8 flare, u8 reflection, u8 los, u8 trail,
                                 float angle, bool neon, float pull, bool full, float fade, bool below, bool core)
        {
            using namespace sa::addr;
            CVector pos = offset;
            if (StoriesCarLights(car))
            {
                const auto model = *reinterpret_cast<const uint16_t*>(car + EntityModelOffset);
                const auto* info = ModelInfo(model);
                const auto* points = *reinterpret_cast<const CVector* const*>(info + sa::CVehicleFeatures::VehicleStructure);
                constexpr bool rear = Pass == 2;
                const unsigned lamp = id - reinterpret_cast<uintptr_t>(car);
                // Keep the attachment in object space. SA otherwise adds its
                // world forward vector to the local headlight offset.
                pos = points[(rear ? 1 : 0) + (lamp & 2)];
                if (!pos.x && !pos.y && !pos.z)
                    return;
                if (!(lamp & 1))
                    pos.x = -pos.x;
                if (Current()->m_pWorld->m_Weather.m_Graphics.m_Filter == eColourFilter::LeedsPS2 &&
                    Current()->m_pWorld->m_apCoronaTextures[8])
                {
                    // The main pass submits both PS2 layers. SA's separate line pass has different thresholds.
                    if constexpr (Pass != 0)
                        RegisterLamp(id, car, pos, rear, red != 0, range / 150.f);
                    return;
                }
                // SLUS-21423 0x133650 / 0x134580 and SLUS-21590 0x1462B0 /
                // 0x147268 use the same rear pair for white reverse lights.
                if (rear && *reinterpret_cast<const float*>(car + VehiclePedals) < 0.f)
                    red = green = blue = red ? u8(128.f * (.8f + .4f * angle * angle)) : 120;
            }
            registerLamp[Pass](id, car, red, green, blue, alpha, pos, size, range, texture, flare, reflection,
                               los, trail, angle, neon, pull, full, fade, below, core);
        }

        // CVehicleModelInfo overwrites MatFX with 0.25 at instantiation and
        // later with SA's per-vehicle light level. VCS stores an individual
        // coefficient per material, including zero for some materials.
        // Keep SA's live values for host draws and retain the source values across device resets.
        std::map<tMaterial*, float> sourceCoefficients;
        template <bool Initializing>
        tMaterial* __cdecl SetCoefficient(tMaterial* material, float coefficient)
        {
            // Both call sites can resolve to the very same RenderWare setter.
            // Use the call site to distinguish a new material from a light update.
            if ((selected || lcsSelected) && booted &&
                reinterpret_cast<u32(__cdecl*)(tMaterial*)>(GetEffects)(material) == EnvMap &&
                (Initializing || !sourceCoefficients.contains(material)))
                sourceCoefficients[material] =
                    reinterpret_cast<float(__cdecl*)(tMaterial*)>(GetEnvMapCoefficient)(material);
            return (Initializing ? initCoefficient : updateCoefficient)(material, coefficient);
        }

        bool Render(tHeader* header, tInstance* instance, u32 flags, void* texture)
        {
            // Preserve custom declarations, prelighting and SA's emissive lights.
            if ((flags & (Normals | Light | Prelit)) != (Normals | Light) || !(flags & Textured) ||
                instance->vertexAlpha || instance->vertexShader || !Active())
                return false;
            const auto& weather = Current()->m_pWorld->m_Weather;
            if (weather.m_Graphics.m_Vehicles == eVehiclePipe::SaPC)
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
            {
                const auto it = sourceCoefficients.find(material);
                reflection = it != sourceCoefficients.end()
                                 ? it->second
                                 : reinterpret_cast<float(__cdecl*)(tMaterial*)>(GetEnvMapCoefficient)(material);
            }
            auto mesh = Bind(header, instance, texture);
            mesh.reflection = reflection;
            if (!renderer.Render(Device(), mesh, weather.m_Current, weather.m_Graphics))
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

    void RenderVehicleStreaks()
    {
        using namespace sa::addr;
        if (streaks.empty())
            return;
        if (!mesh::Active() || Current()->m_pWorld->m_Weather.m_Graphics.m_Filter != eColourFilter::LeedsPS2)
        {
            streaks.clear();
            return;
        }
        // RwIm2DVertex and RwDevice::fpIm2DRenderPrimitive, SA 1.0 US.
        struct tVertex
        {
            float x, y, z, rhw;
            u32 colour;
            float u, v;
        };
        using Draw = int(__cdecl*)(int, const tVertex*, int);
        using Clear = bool(__cdecl*)(const CVector&, const CVector&, bool, bool, bool, bool, bool, bool, bool);
        const auto clear = reinterpret_cast<Clear>(GetIsLineOfSightClear);
        const auto camera = CCoronas::CameraPosition();
        const auto now = *reinterpret_cast<const u32*>(TimeInMilliseconds);
        const int width = *reinterpret_cast<const int*>(ScreenWidth), height = *reinterpret_cast<const int*>(ScreenHeight);
        CCoronas state;
        if (!state.BeginLines())
            return;
        const auto engine = *reinterpret_cast<const uintptr_t*>(RwEngineInstance);
        const auto draw = *reinterpret_cast<const Draw*>(engine + 0x30);
        for (auto it = streaks.begin(); it != streaks.end();)
        {
            auto& streak = it->second;
            if (!streak.pending)
            {
                it = streaks.erase(it);
                continue;
            }
            ++it;
            streak.pending = false;
            auto& points = streak.points;
            auto& p = points[0];
            CVector screen;
            float scale;
            if (CCoronas::Project(streak.position, screen, scale, true) && screen.x >= 0 && screen.x < width &&
                screen.y >= 0 && screen.y < height)
            {
                if (!streak.checked || now - streak.checked > 2000)
                {
                    streak.visible = clear(streak.position, camera, true, true, false, false, false, true, false);
                    streak.checked = now;
                }
                p.x = std::floor(screen.x);
                p.y = std::floor(screen.y);
                // The disc rejects jumps of more than 50 pixels at PS2 resolution.
                p.valid = streak.visible && (!points[1].valid ||
                          (std::abs(p.x - points[1].x) <= 50.f * width / 640.f &&
                           std::abs(p.y - points[1].y) <= 50.f * height / 448.f));
            }
            else
                streak.checked = 0;

            tVertex lines[10];
            int count = 0;
            for (unsigned i = 0; i < 5; ++i)
                if (points[i].valid && points[i + 1].valid)
                    for (unsigned age : {i, i + 1})
                    {
                        const auto& sample = points[age];
                        const unsigned weight = (6 - age) * 128 / 6;
                        const u32 rgb = (sample.red * weight >> 8) << 16 | (sample.green * weight >> 8) << 8 |
                                        (sample.blue * weight >> 8);
                        lines[count++] = {sample.x, sample.y, 0.f, 1.f, 0xff000000 | rgb, 0.f, 0.f};
                    }
            if (count)
                draw(1, lines, count); // rwPRIMTYPELINELIST
        }
    }

    void InstallVehicleRender()
    {
        sprite = reinterpret_cast<SpriteFn>(OriginalCall(SpriteCall, sa::addr::RenderSpriteAspect));
        Branch(SpriteCall, uintptr_t(&OnLampSprite), 0xE8);
        lightStatus = reinterpret_cast<LightStatusFn>(OriginalCall(RightRearCall, 0x6C2130));
        Branch(RightRearCall, uintptr_t(&RightRearStatus), 0xE8);
        const LampFn lamps[] = {VehicleLamp<0>, VehicleLamp<1>, VehicleLamp<2>};
        for (unsigned i = 0; i < std::size(lamps); ++i)
        {
            registerLamp[i] = reinterpret_cast<LampFn>(OriginalCall(LampCalls[i], 0x6FC580));
            Branch(LampCalls[i], uintptr_t(lamps[i]), 0xE8);
        }
        drawMesh = reinterpret_cast<DrawFn>(OriginalCall(CarMeshCall, MeshDraw));
        initCoefficient =
            reinterpret_cast<SetCoefficientFn>(OriginalCall(InitCoefficientCall, SetEnvMapCoefficient));
        updateCoefficient =
            reinterpret_cast<SetCoefficientFn>(OriginalCall(UpdateCoefficientCall, SetEnvMapCoefficient));
        Branch(CarMeshCall, uintptr_t(&Draw), 0xE8);
        Branch(InitCoefficientCall, uintptr_t(&SetCoefficient<true>), 0xE8);
        Branch(UpdateCoefficientCall, uintptr_t(&SetCoefficient<false>), 0xE8);
    }

    void CaptureVehicleReflection()
    {
        if (mesh::Active() && Current()->m_pWorld->m_Weather.m_Graphics.m_Vehicles != eVehiclePipe::SaPC &&
            renderer.Capture(mesh::Device()) && !reportedCapture)
        {
            LogLine("VEHICLE_RENDER reflection=128x128");
            reportedCapture = true;
        }
    }

    void CloseVehicleRender(bool releaseMaterials)
    {
        streaks.clear();
        if (releaseMaterials)
            sourceCoefficients.clear();
        renderer.Close();
        reportedDraw = reportedCapture = reportedReflection = false;
    }
} // namespace stories::host
