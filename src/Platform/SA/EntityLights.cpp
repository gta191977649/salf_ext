#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Core/Game.h"
#include "Renderer/EntityLights.h"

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
            u8 flags[5], shadowStrength, rest[22];
        };
        static_assert(sizeof(tEffect) == 0x40 && offsetof(tEffect, type) == 0xC &&
                      offsetof(tEffect, red) == 0x10 && offsetof(tEffect, coronaSize) == 0x1C &&
                      offsetof(tEffect, shadowStrength) == 0x29);
        static_assert(sizeof(CVector) == 12 && std::is_trivially_copyable_v<CVector>);

        using ProcessFn = void(__thiscall*)(void*);
        using EffectFn = const tEffect*(__thiscall*)(void*, int);
        using PointFn = void(__cdecl*)(u8, CVector, CVector, float, float, float, float, u8, bool, void*);
        using ShadowFn = bool(__cdecl*)(u32, u8, void*, const CVector&, float, float, float, float, int16_t, u8,
                                        u8, u8, float, float, float, bool, float);
        ProcessFn processLights;
        EffectFn getEffect;
        PointFn addLight;
        ShadowFn storeShadow;

        // ProcessLightsForEntity consumes each effect synchronously on the render thread.
        struct tLightPass
        {
            float spriteSize, brightness;
            tEffect effect;
        };
        tLightPass* activePass = nullptr;

        void __fastcall OnProcessLights(void* entity, void*)
        {
            const auto& game = Current();
            if (!booted || !selected || !game || game->m_bStopped || !game->m_pWorld ||
                !game->m_pWorld->m_Weather.m_bUpdated)
                return processLights(entity);

            const auto& time = game->m_pWorld->m_Weather.m_Current;
            tLightPass pass{time[28], time[29], {}};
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
                red = CEntityLights::ShadowChannel(effect.red, effect.shadowStrength);
                green = CEntityLights::ShadowChannel(effect.green, effect.shadowStrength);
                blue = CEntityLights::ShadowChannel(effect.blue, effect.shadowStrength);
            }
            return storeShadow(id, type, texture, position, frontX, frontY, sideX, sideY, intensity, red, green,
                               blue, zDistance, scale, distance, temporary, up);
        }
    } // namespace

    void InstallEntityLights()
    {
        using namespace sa::addr;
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
