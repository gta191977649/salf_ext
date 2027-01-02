#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Core/Game.h"
#include "Renderer/EntityLights.h"
#include "Renderer/Coronas.h"
#include "World/World.h"

namespace stories::host
{
    namespace
    {
        // SA 1.0 C2dEffect. Keep the plugin's flags, texture pointers and other data intact.
        struct tEffect
        {
            CVector position;
            u8 type, padding[3];
            u8 red, green, blue, alpha;
            float farClip, pointRange, coronaSize, shadowSize;
            u8 flags[5], shadowStrength, offsets[6];
            void* corona;
            void* shadow;
            u8 rest[8];
        };
        static_assert(sizeof(tEffect) == 0x40 && offsetof(tEffect, type) == 0xC &&
                      offsetof(tEffect, red) == 0x10 && offsetof(tEffect, coronaSize) == 0x1C &&
                      offsetof(tEffect, shadowStrength) == 0x29 && offsetof(tEffect, corona) == 0x30 &&
                      offsetof(tEffect, shadow) == 0x34);
        static_assert(sizeof(CVector) == 12 && std::is_trivially_copyable_v<CVector>);

        using ProcessFn = void(__thiscall*)(void*);
        using EffectFn = const tEffect*(__thiscall*)(void*, int);
        using PointFn = void(__cdecl*)(u8, CVector, CVector, float, float, float, float, u8, bool, void*);
        using ShadowFn = bool(__cdecl*)(u32, u8, void*, const CVector&, float, float, float, float, int16_t, u8,
                                        u8, u8, float, float, float, bool, float);
        using ReflectionFn = void(__cdecl*)();
        using SpriteFn = void(__cdecl*)(CVector, float, float, u8, u8, u8, int16_t, float, u8);
        ReflectionFn renderReflections;
        SpriteFn reflectionSprite;
        ProcessFn processLights;
        EffectFn getEffect;
        PointFn addLight;
        ShadowFn storeShadow;

        // SLUS-21423 0x258A90 and SA 0x6FB630 share the ground trace,
        // 20-unit height test, 55-unit clip and 0.75 x 2 reflected sprite.
        // Keep SA's live pool and height cache, including relocated pools.
        void __cdecl OnRenderReflections()
        {
            const auto& game = Current();
            if (!booted || !lcsSelected || !game || game->m_bStopped || !game->m_pWorld ||
                game->m_pWorld->m_Weather.m_Graphics.m_Buildings == eVisualStyle::SaPC)
                return renderReflections();
            auto& texture = reinterpret_cast<void**>(sa::addr::CoronaTextures)[3];
            auto* original = texture;
            if (auto* particle = game->m_pWorld->m_apCoronaTextures[3])
                texture = particle;
            renderReflections();
            texture = original;
        }

        extern "C" __attribute__((used, regparm(1))) void
        StoriesReflectionSprite(const u8* fade, CVector pos, float width, float height, u8 red, u8 green, u8 blue,
                                int16_t intensity, float reciprocal, u8 alpha)
        {
            // SLUS-21423 multiplies RGB by faded intensity / 255 and submits 255. Apply
            // that factor to the sprite intensity to preserve SA's existing distance terms.
            const auto& game = Current();
            if (booted && lcsSelected && game && !game->m_bStopped && game->m_pWorld &&
                game->m_pWorld->m_Weather.m_Graphics.m_Buildings != eVisualStyle::SaPC)
                intensity = *fade;
            reflectionSprite(pos, width, height, red, green, blue, intensity, reciprocal, alpha);
        }

        __attribute__((naked)) void OnReflectionSprite()
        {
            // SA US 1.0 keeps ESI at CRegisteredCorona + 0x30 throughout this call.
            // Pass it in EAX without changing the original cdecl argument stack.
            __asm__("movl %esi, %eax\n"
                    "jmp _StoriesReflectionSprite");
        }

        // ProcessLightsForEntity consumes each effect synchronously on the render thread.
        struct tLightPass
        {
            float spriteSize, brightness;
            void* corona;
            void* shadow;
            tEffect effect;
            const u8* room = nullptr;
        };
        tLightPass* activePass = nullptr;

        void __fastcall OnProcessLights(void* entity, void*)
        {
            const auto& game = Current();
            if (!booted || (!selected && !lcsSelected) || !game || game->m_bStopped || !game->m_pWorld ||
                !game->m_pWorld->m_Weather.m_bUpdated ||
                game->m_pWorld->m_Weather.m_Graphics.m_Buildings == eVisualStyle::SaPC)
                return processLights(entity);

            const auto& time = game->m_pWorld->m_Weather.m_Current;
            tLightPass pass{
                time[28], time[29], game->m_pWorld->m_apCoronaTextures[0], game->m_pWorld->m_pExplosionShadow, {}};
            const auto item = static_cast<const u8*>(entity);
            if (game->m_pWorld->IsVcs() && game->m_pWorld->m_nArea && item[sa::addr::EntityAreaOffset])
                pass.room = item;
            auto* previous = std::exchange(activePass, &pass);
            // SA 0x6FCF60 multiplies RGB by brightness / 10 before narrowing to bytes.
            // Use unit gain here so blinking and day/night fades still work independently.
            auto& colours = *reinterpret_cast<CWeather::Colours*>(sa::addr::CurrentColours);
            const float oldBrightness = std::exchange(colours.brightness, 10.f);
            processLights(entity);
            colours.brightness = oldBrightness;
            activePass = previous;
        }

        const tEffect* __fastcall OnGetEffect(void* model, void*, int index)
        {
            const auto* source = getEffect(model, index);
            if (!activePass || !source || source->type != 0)
                return source;
            auto& effect = activePass->effect;
            std::memcpy(&effect, source, sizeof(effect));
            effect.coronaSize = CEntityLights::CoronaRadius(source->coronaSize, activePass->spriteSize);
            // A world-space lamp halo can fill the entire screen in a small
            // room. Limit its angular radius near the camera. Leave the light
            // range, actual illumination and fixed-size sprites untouched.
            if (const auto* item = activePass->room; item && source->coronaSize > 0.f)
            {
                using namespace sa::addr;
                auto p = source->position;
                if (const auto* m = *reinterpret_cast<const u8* const*>(item + PlaceableMatrix))
                {
                    auto axis = [m](int offset) { return *reinterpret_cast<const CVector*>(m + offset); };
                    p = axis(MatrixPosition) + axis(0) * p.x + axis(16) * p.y + axis(MatrixUp) * p.z;
                }
                else
                {
                    const auto heading = *reinterpret_cast<const float*>(item + SimpleHeading);
                    const float c = std::cos(heading), s = std::sin(heading);
                    p = *reinterpret_cast<const CVector*>(item + SimplePosition) +
                        CVector{c * p.x - s * p.y, s * p.x + c * p.y, p.z};
                }
                effect.coronaSize =
                    std::min(effect.coronaSize, .04f * (p - CCoronas::CameraPosition()).GetLength());
            }
            if (lcsSelected)
            {
                // The LCS disc uses coronastar and shad_exp. Leave other mod textures alone.
                auto useParticle = [](void*& texture, void* particle, const char* name)
                {
                    if (particle && (!texture || !std::strncmp(static_cast<char*>(texture) + 0x10, name, 32)))
                        texture = particle;
                };
                useParticle(effect.corona, activePass->corona, "coronastar");
                useParticle(effect.shadow, activePass->shadow, "shad_exp");
            }
            return &effect;
        }

        void __cdecl OnAddLight(u8 type, CVector position, CVector direction, float radius, float red, float green,
                                float blue, u8 fog, bool shadows, void* entity)
        {
            // SA shares the call with fog-only lights. Only ordinary point lights use SprBght.
            if (activePass && type == 0)
            {
                red = CEntityLights::PointChannel(red, activePass->brightness);
                green = CEntityLights::PointChannel(green, activePass->brightness);
                blue = CEntityLights::PointChannel(blue, activePass->brightness);
            }
            addLight(type, position, direction, radius, red, green, blue, fog, shadows, entity);
        }

        bool __cdecl OnStoreShadow(u32 id, u8 type, void* texture, const CVector& position, float frontX,
                                   float frontY, float sideX, float sideY, int16_t intensity, u8 red, u8 green,
                                   u8 blue, float zDistance, float scale, float distance, bool temporary, float up)
        {
            // Only the active additive 2DFX call is hooked. SA has already truncated its RGB.
            if (activePass && type == 2)
            {
                const auto& effect = activePass->effect;
                if (lcsSelected)
                {
                    // SLUS-21423 0x259DC8 sends RGB directly to 0x2DB8F0. SA
                    // already supplies intensity 128, Z range 15 and fade distance 40.
                    red = effect.red;
                    green = effect.green;
                    blue = effect.blue;
                }
                else
                {
                    red = CEntityLights::ShadowChannel(effect.red, effect.shadowStrength);
                    green = CEntityLights::ShadowChannel(effect.green, effect.shadowStrength);
                    blue = CEntityLights::ShadowChannel(effect.blue, effect.shadowStrength);
                }
            }
            // SA and both Stories archives reference shad_exp for additive
            // light projections. After a world change the DFF may be read
            // before the particle TXD. Prefer any resolved mod texture.
            if (!texture && type == 2)
            {
                const auto& game = Current();
                if ((selected || lcsSelected) && game && game->m_pWorld)
                    texture = game->m_pWorld->m_pExplosionShadow;
                if (!texture)
                    texture = *reinterpret_cast<void**>(0xC403F4); // gpShadowExplosionTex
                if (!texture)
                    return false;
            }
            return storeShadow(id, type, texture, position, frontX, frontY, sideX, sideY, intensity, red, green,
                               blue, zDistance, scale, distance, temporary, up);
        }
    } // namespace

    void InstallEntityLights()
    {
        using namespace sa::addr;
        renderReflections = reinterpret_cast<ReflectionFn>(OriginalCall(RenderReflectionsCall, RenderReflections));
        reflectionSprite = reinterpret_cast<SpriteFn>(OriginalCall(ReflectionSpriteCall, BufferedSprite));
        Branch(RenderReflectionsCall, uintptr_t(&OnRenderReflections), 0xE8);
        Branch(ReflectionSpriteCall, uintptr_t(&OnReflectionSprite), 0xE8);
        processLights = reinterpret_cast<ProcessFn>(OriginalCall(ProcessLightsCall, ProcessLightsForEntity));
        getEffect = reinterpret_cast<EffectFn>(OriginalCall(LightEffectCall, Get2dEffect));
        addLight = reinterpret_cast<PointFn>(OriginalCall(EntityPointLightCall, AddPointLight));
        storeShadow = reinterpret_cast<ShadowFn>(OriginalCall(EntityShadowCall, StoreStaticShadow));
        Branch(LightEffectCall, uintptr_t(&OnGetEffect), 0xE8);
        Branch(EntityPointLightCall, uintptr_t(&OnAddLight), 0xE8);
        Branch(EntityShadowCall, uintptr_t(&OnStoreShadow), 0xE8);
        Branch(ProcessLightsCall, uintptr_t(&OnProcessLights), 0xE8);
    }
} // namespace stories::host
