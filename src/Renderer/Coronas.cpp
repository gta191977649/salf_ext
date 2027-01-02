#include "Renderer/Coronas.h"
#include <algorithm>
#include <cstring>
#include "Platform/SA/Addresses.h"

namespace stories
{
    std::span<tRegisteredCorona> CCoronas::Registered()
    {
        using namespace sa::addr;
        // Read the bounds used by CCoronas::Update. SALF replaces the
        // original fixed array with a relocated pool and an end pointer.
        uintptr_t base = RegisteredCoronas, end = base + 64 * sizeof(tRegisteredCorona);
        if (*reinterpret_cast<const u8*>(CoronaPoolStartOperand - 1) == 0xBE &&
            std::memcmp(reinterpret_cast<const void*>(CoronaPoolEndCompare), "\x3B\x35", 2) == 0)
        {
            std::memcpy(&base, reinterpret_cast<const void*>(CoronaPoolStartOperand), sizeof(base));
            const uintptr_t* limit;
            std::memcpy(&limit, reinterpret_cast<const void*>(CoronaPoolEndCompare + 2), sizeof(limit));
            end = *limit;
        }
        if (!base || end < base || (end - base) % sizeof(tRegisteredCorona) ||
            (end - base) / sizeof(tRegisteredCorona) > 65536)
            return {};
        return {reinterpret_cast<tRegisteredCorona*>(base), (end - base) / sizeof(tRegisteredCorona)};
    }

    void CCoronas::ReleaseScriptLights(std::span<void* const> textures)
    {
        // Fading SA coronas can outlive the VCS texture dictionary on a game switch.
        for (auto& light : Registered())
        {
            if (light.texture && std::find(textures.begin(), textures.end(), light.texture) != textures.end())
            {
                light.id = 0;
                light.texture = nullptr;
            }
        }
    }

    bool CCoronas::RegisterScriptLight(u32 id, CVector position, float size, void* image, u8 flare,
                                        u8 red, u8 green, u8 blue, u8 alpha, float farClip, void* vehicle)
    {
        if (!image || flare > 2 || !std::isfinite(size))
            return false;
        using Register = void(__cdecl*)(u32, void*, u8, u8, u8, u8, const CVector&, float, float, void*,
                                         u8, u8, u8, u8, float, bool, float, bool, float, bool, bool);
        reinterpret_cast<Register>(sa::addr::RegisterCorona)(
            id, vehicle, red, green, blue, alpha, position, std::abs(size), farClip, image, flare,
            vehicle ? 1 : 0, vehicle ? 0 : 1, vehicle ? 1 : 0, 0.f, false, vehicle ? 0.f : 1.5f,
            false, 15.f, false, false);
        return true;
    }

    namespace
    {
        using ProjectFn = bool(__cdecl*)(const CVector&, CVector*, float*, float*, bool, bool);
        using GetStateFn = int(__cdecl*)(int, void*);
        using SetStateFn = int(__cdecl*)(int, uintptr_t);
        // Raster, depth test/write, source/destination blend, vertex alpha and fog.
        constexpr int states[] = {1, 6, 8, 10, 11, 12, 14};
    } // namespace

    CVector CCoronas::CameraPosition()
    {
        const auto matrix = *reinterpret_cast<const uintptr_t*>(sa::addr::TheCamera + 0x14);
        return *reinterpret_cast<const CVector*>(matrix ? matrix + 0x30 : sa::addr::TheCamera + 4);
    }

    bool CCoronas::Project(const CVector& position, CVector& screen, float& scale, bool checkFar)
    {
        float scaleX;
        return reinterpret_cast<ProjectFn>(sa::addr::CalcScreenCoors)(position, &screen, &scaleX, &scale, checkFar,
                                                                      true) &&
               screen.z > 0.f && scale > 0.f;
    }

    bool CCoronas::Begin(unsigned texture, bool depthTest, void* raster, bool alphaBlend)
    {
        if (!raster)
        {
            const auto tex = reinterpret_cast<void* const* const*>(sa::addr::CoronaTextures)[texture];
            if (tex)
                raster = *tex;
        }
        return raster && Bind(raster, depthTest, alphaBlend);
    }

    bool CCoronas::BeginLines()
    {
        return Bind(nullptr, false, false);
    }

    bool CCoronas::Bind(void* raster, bool depthTest, bool alphaBlend)
    {
        const auto engine = *reinterpret_cast<const uintptr_t*>(sa::addr::RwEngineInstance);
        if (!engine)
            return false;
        const auto get = *reinterpret_cast<const GetStateFn*>(engine + 0x24);
        const auto set = *reinterpret_cast<const SetStateFn*>(engine + 0x20);
        const uintptr_t values[] = {uintptr_t(raster),    depthTest, 0, alphaBlend ? 5u : 2u,
                                    alphaBlend ? 6u : 2u, 1,         0};
        static_assert(std::size(states) == std::size(values) &&
                      std::size(states) == std::extent_v<decltype(m_aPrevious)>);
        for (unsigned i = 0; i < std::size(states); ++i)
            if (!get(states[i], &m_aPrevious[i]))
                return false;
        m_bActive = true;
        for (unsigned i = 0; i < std::size(states); ++i)
            if (!set(states[i], values[i]))
                return false;
        return true;
    }

    CCoronas::~CCoronas()
    {
        if (!m_bActive)
            return;
        const auto engine = *reinterpret_cast<const uintptr_t*>(sa::addr::RwEngineInstance);
        const auto set = *reinterpret_cast<const SetStateFn*>(engine + 0x20);
        for (unsigned i = 0; i < std::size(states); ++i)
            set(states[i], m_aPrevious[i]);
    }

    void CCoronas::HideSun()
    {
        *reinterpret_cast<float*>(sa::addr::SunScreenX) = 1000000.f;
        *reinterpret_cast<float*>(sa::addr::SunScreenY) = 1000000.f;
    }

    tSunRadii CCoronas::SunRadii(const CTimeCycle::Row& time, float altitude, eStory sky, u8 jitter)
    {
        if (sky == eStory::LCS)
        {
            // SLUS-21423 0x259B70 and 0x259778. Negative sizes are fixed radii.
            const float radius = time[27] > 0.f ? time[27] * time[28] : -time[27];
            return {altitude > -.2f ? radius * (10.f + .005f * jitter) : 0.f,
                    altitude > 0.f ? radius * 25.f : 0.f};
        }
        // VCS applies the decoded sprite size once at registration, after the ID multiplier.
        const float size = time[27] <= 32.f ? time[27] * time[28] : std::min(time[27] / 10.f, 7.f);
        return {altitude > -.2f ? size * 10.64f : 0.f, altitude > 0.f ? size * 20.f : 0.f};
    }

    float CCoronas::SunScale(float extent, float field, float adjusted, float depth)
    {
        if (!(depth > 0.f && field > 0.f && field < 180.f && adjusted > 0.f && adjusted < 180.f))
            return 0.f;
        // SkyGfx-VCS maps the PS2 480 x 448 sprite scales from 640 x 448 at 4:3.
        constexpr float halfDegrees = 3.14159265f / 360.f;
        return .75f * extent * std::tan(field * halfDegrees) / (depth * std::tan(adjusted * halfDegrees));
    }

    CCoronas::tProjection CCoronas::SkyProjection()
    {
        using namespace sa::addr;
        const float width = float(*reinterpret_cast<const int*>(ScreenWidth));
        const float height = float(*reinterpret_cast<const int*>(ScreenHeight));
        // SA's stock horizontal lens is already 70 degrees. Keep scripted lenses unchanged.
        const auto field =
            reinterpret_cast<float(__thiscall*)(void*)>(FindCamFov)(reinterpret_cast<void*>(TheCamera));
        const float fov = *reinterpret_cast<const float*>(DrawFov);
        const float aspect = *reinterpret_cast<const float*>(DrawAspectRatio);
        return {SunScale(width, field, fov, 1.f), SunScale(height * aspect, field, fov, 1.f)};
    }

    void CCoronas::RenderSun(const CTimeCycle::Row& time, tSunIntensity intensity, void* raster, eStory sky, u8 jitter)
    {
        using namespace sa::addr;
        HideSun();
        const auto index = *reinterpret_cast<const u32*>(CurrentStoredValue) & 15u;
        const auto direction = reinterpret_cast<const CVector*>(VectorToSun)[index];
        const auto radii = SunRadii(time, direction.z, sky, jitter);
        const float above = 1.f - std::clamp(*reinterpret_cast<const float*>(UnderWaterness), 0.f, 1.f);
        CVector screen;
        float unused;
        if (radii.core <= 0.f || above <= 0.f ||
            !Project(CameraPosition() + direction * 150.f, screen, unused, true))
            return;
        *reinterpret_cast<float*>(SunScreenX) = screen.x;
        *reinterpret_cast<float*>(SunScreenY) = screen.y;
        const auto lens = SkyProjection();
        const float fog = 1.f + std::clamp(*reinterpret_cast<const float*>(Foggyness), 0.f, 1.f) *
                                    std::min(1.f, screen.z / 40.f);
        // SLUS-21590 0x27C860 changes the core depth after projection. Both sprites
        // retain the original reciprocal depth for size and rotation.
        const float reciprocal = 1.f / screen.z;
        const float sx = lens.x * reciprocal * fog;
        const float sy = lens.y * reciprocal * fog;
        if (!(sx > 0.f && sy > 0.f))
            return;
        auto draw = [&](float radius, int colour, u8 alpha, bool depthTest, float depth)
        {
            CCoronas batch;
            if (radius <= 0.f || !alpha || !batch.Begin(0, depthTest, raster))
                return;
            using RenderFn = void(__cdecl*)(CVector, float, float, u8, u8, u8, int16_t, float, float, u8);
            reinterpret_cast<RenderFn>(RenderSpriteAspect)(
                {screen.x, screen.y, depth - 1.5f}, radius * sx, radius * sy, u8(time[colour] / fog),
                u8(time[colour + 1] / fog), u8(time[colour + 2] / fog), int16_t(above * alpha), reciprocal,
                reciprocal * 20.f, 255);
        };
        // ID 1 is behind foreground geometry. Only ID 2 bypasses the depth test.
        draw(radii.core, 21, intensity.core, true, .95f * *reinterpret_cast<const float*>(DrawFarClip));
        draw(radii.halo, 24, intensity.halo, false, screen.z);
    }
} // namespace stories
