#include "Core/GameResources.h"
#include "Platform/SA/WaterRender.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Core/Game.h"
#include "Renderer/Coronas.h"

namespace stories::host
{
    namespace
    {
        using RenderFn = void(__cdecl*)();
        using TransformFn = void*(__cdecl*)(CWaterLevel::tVertex*, unsigned, void*, unsigned);
        using LevelFn = bool(__cdecl*)(float, float, float, float&, u8, CVector*);
        LevelFn cameraWaterLevel;
        RenderFn renderSurface, renderSubmerged;
        TransformFn transformBatch, transformFinal;
        // Valid only for the synchronous CWaterLevel::RenderWater call on the render thread.
        CWaterRender* activeWater = nullptr;

        bool __cdecl OnCameraWaterLevel(float x, float y, float z, float& height, u8 touching, CVector* normal)
        {
            const auto& game = Current();
            if (!booted || (!selected && !lcsSelected) || !game || game->m_bStopped || !game->m_pWorld ||
                *reinterpret_cast<const bool*>(sa::addr::MenuActive))
                return cameraWaterLevel(x, y, z, height, touching, normal);

            // CCamera::Process probes 0.4 units along the view direction. In shallow views that
            // point crosses the surface as the camera rotates. Only change this camera query.
            const auto eye = CCoronas::CameraPosition();
            if (!cameraWaterLevel(eye.x, eye.y, eye.z, height, touching, normal))
                return false;
            height = CWaterLevel::CameraWaterHeight(height, eye.z, z);
            return true;
        }

        template <RenderFn& renderWater> void __cdecl OnRenderWater()
        {
            auto& game = Current();
            if (!booted || (!selected && !lcsSelected) || !game || !game->m_pWorld || game->m_bStopped ||
                !game->m_pWorld->m_Weather.m_bUpdated || *reinterpret_cast<const bool*>(sa::addr::MenuActive))
                return renderWater();

            const auto eye = CCoronas::CameraPosition();
            if (!std::isfinite(eye.x) || !std::isfinite(eye.y) || !std::isfinite(eye.z))
                return renderWater();
            auto& colours = *reinterpret_cast<CWeather::Colours*>(sa::addr::CurrentColours);
            game->m_WaterRender.Render(renderWater, game->m_pWorld->m_Weather, colours.water[3], eye);
        }

        template <TransformFn& Original>
        void* __cdecl OnTransform(CWaterLevel::tVertex* vertices, unsigned count, void* matrix, unsigned flags)
        {
            if (activeWater && vertices && count <= 2048 && !matrix && flags == 1 &&
                activeWater->Shade({vertices, count}))
                return nullptr;
            return Original(vertices, count, matrix, flags);
        }
    } // namespace

    void CWaterRender::Install()
    {
        using namespace sa::addr;
        // Chain SALF's CGuestWaterSurface handler when installed.
        cameraWaterLevel = reinterpret_cast<LevelFn>(OriginalCall(CameraWaterLevelCall, GetWaterLevel));
        Branch(CameraWaterLevelCall, uintptr_t(&OnCameraWaterLevel), 0xe8);
        // SA moves the water pass after transparent entities as soon as the camera touches water.
        renderSurface = reinterpret_cast<RenderFn>(OriginalCall(RenderWaterCall, RenderWater));
        renderSubmerged = reinterpret_cast<RenderFn>(OriginalCall(RenderWaterSubmergedCall, RenderWater));
        transformBatch = reinterpret_cast<TransformFn>(OriginalCall(WaterBatchCall, Im3DTransform));
        transformFinal = reinterpret_cast<TransformFn>(OriginalCall(WaterFinalCall, Im3DTransform));
        Branch(RenderWaterCall, uintptr_t(&OnRenderWater<renderSurface>), 0xe8);
        Branch(RenderWaterSubmergedCall, uintptr_t(&OnRenderWater<renderSubmerged>), 0xe8);
        Branch(WaterBatchCall, uintptr_t(&OnTransform<transformBatch>), 0xe8);
        Branch(WaterFinalCall, uintptr_t(&OnTransform<transformFinal>), 0xe8);
    }

    void CWaterRender::Initialise()
    {
        auto path = ResourcePath("PARTICLES");
        if (auto it = activeMods.find(lcsSelected ? "lcparticle.txd" : "vcparticle.txd"); it != activeMods.end())
            path = fs::path(CFileMgr::Lab) / it->second;
        try
        {
            m_pDictionary = LoadDictionary(path);
        }
        catch (const std::runtime_error& error)
        {
            LogLine("WATER fallback dictionary=%s reason=%s", path.string().c_str(), error.what());
            return;
        }
        if (!m_pDictionary)
        {
            LogLine("WATER fallback dictionary=%s", path.string().c_str());
            return;
        }
        m_pSurface = ParticleRaster("waterclear256");
        m_pWake = ParticleRaster("waterwake");
        m_pReflection = ParticleRaster("waterreflection2");
        LogLine("WATER dictionary=%s surface=%d wake=%d reflection=%d", path.string().c_str(), !!m_pSurface,
                !!m_pWake, !!m_pReflection);
    }

    void* CWaterRender::ParticleTexture(const char* name) const
    {
        if (!m_pDictionary)
            return nullptr;
        return reinterpret_cast<void*(__cdecl*)(void*, const char*)>(sa::addr::FindTexture)(m_pDictionary, name);
    }

    void* CWaterRender::ParticleRaster(const char* name) const
    {
        auto texture = static_cast<void**>(ParticleTexture(name));
        return texture ? *texture : nullptr;
    }

    CWaterRender::~CWaterRender()
    {
        if (m_pDictionary)
            reinterpret_cast<int(__cdecl*)(void*)>(sa::addr::DestroyTxd)(m_pDictionary);
    }

    void CWaterRender::Render(RenderFn original, const CWeather& weather, float& alpha, CVector eye)
    {
        const auto pipe = weather.m_Graphics.m_Buildings;
        if (!m_pSurface || activeWater || pipe == eVisualStyle::SaPC)
            return original();
        auto& surface = *reinterpret_cast<void**>(sa::addr::WaterRaster);
        auto& wake = *reinterpret_cast<void**>(sa::addr::WaterWakeRaster);
        m_bLiberty = pipe == eVisualStyle::LcsPS2 || pipe == eVisualStyle::LcsPSP;
        if (m_bLiberty)
            m_Level.UpdateLiberty(weather.m_Current, eye, weather.Wind(),
                                  *reinterpret_cast<const u32*>(sa::addr::TimeInMilliseconds));
        else
            m_Level.SetWaterColour(weather.m_Current, eye.z);
        const auto oldSurface = std::exchange(surface, m_pSurface);
        const auto oldWake = std::exchange(wake, m_pWake ? m_pWake : wake);
        const float oldAlpha = std::exchange(alpha, float(m_Level.m_nAlpha));
        m_nShaded = m_nReflections = 0;
        // SA computes the boundary of its two-unit grid inside RenderWater. Keep every
        // displaced point inside it, so a flat polygon can never meet a moving edge.
        auto& detail = *reinterpret_cast<int*>(sa::addr::DetailedWaterDistance);
        auto& range = *reinterpret_cast<std::array<int, 4>*>(sa::addr::WaterCameraRange);
        const auto previousRange = range;
        const auto previousDetail = detail;
        if (m_bLiberty)
            detail = std::max(detail, CWaterLevel::LibertyFlatDistance);
        activeWater = this;
        original();
        activeWater = nullptr;
        if (m_bLiberty)
        {
            detail = previousDetail;
            range = previousRange;
        }
        alpha = oldAlpha;
        wake = oldWake;
        surface = oldSurface;
        if (!m_bReported && m_nShaded)
        {
            LogLine("WATER surface vertices=%u camera_z=%.3f alpha=%u blend=%u pipeline=%s reflection=%u",
                    m_nShaded, eye.z, unsigned(m_Level.m_nAlpha),
                    m_bLiberty ? 255u : unsigned(CWaterLevel::GetBlendAlpha(m_Level.m_nAlpha)),
                    m_bLiberty ? "LCS" : "VCS", m_nReflections);
            m_bReported = true;
        }
        if (m_nReflections && !m_bReflectionReported)
        {
            LogLine("WATER waterreflection2 vertices=%u camera_z=%.3f wind=%.3f", m_nReflections, eye.z,
                    weather.Wind());
            m_bReflectionReported = true;
        }
    }

    bool CWaterRender::Shade(std::span<CWaterLevel::tVertex> vertices)
    {
        // The flush helper is also used by other water effects. Only touch the surface raster.
        auto engine = *reinterpret_cast<uintptr_t*>(sa::addr::RwEngineInstance);
        auto getState = *reinterpret_cast<int(__cdecl**)(int, void*)>(engine + 0x24);
        void* raster = nullptr;
        if (!getState(1, &raster) || raster != m_pSurface)
            return false;
        if (m_bLiberty)
            return RenderLiberty(vertices);
        m_nShaded += m_Level.Shade(vertices);
        return false;
    }

    bool CWaterRender::RenderLiberty(std::span<CWaterLevel::tVertex> vertices)
    {
        using namespace sa::addr;
        // Both SA flush sites submit triangle lists and skip the draw if Transform returns null.
        // Keep their adaptive mesh, dropping only the extra scrolling layer on the same triangles.
        const auto count = *reinterpret_cast<const unsigned*>(WaterIndexCount);
        const auto source = reinterpret_cast<const uint16_t*>(WaterIndices);
        uint16_t indices[4096];
        if (!count || count > std::size(indices) || count % 3)
            return false;
        int used = 0;
        for (unsigned i = 0; i < count; i += 3)
        {
            const auto a = source[i], b = source[i + 1], c = source[i + 2];
            if (a >= vertices.size() || b >= vertices.size() || c >= vertices.size())
                return false;
            if (m_Level.IsDetail(vertices[a]) && m_Level.IsDetail(vertices[b]) && m_Level.IsDetail(vertices[c]))
                continue;
            indices[used++] = a;
            indices[used++] = b;
            indices[used++] = c;
        }
        if (!used)
            return true;

        const auto engine = *reinterpret_cast<const uintptr_t*>(RwEngineInstance);
        const auto get = *reinterpret_cast<int(__cdecl* const*)(int, void*)>(engine + 0x24);
        const auto set = *reinterpret_cast<int(__cdecl* const*)(int, uintptr_t)>(engine + 0x20);
        // Texture, Z write, source and destination blend, vertex alpha and fog.
        constexpr int states[] = {1, 8, 10, 11, 12, 14};
        uintptr_t saved[std::size(states)]{};
        for (unsigned i = 0; i < std::size(states); ++i)
            if (!get(states[i], &saved[i]))
                return false;
        auto draw = [&]()
        {
            if (!reinterpret_cast<TransformFn>(Im3DTransform)(vertices.data(), vertices.size(), nullptr, 1))
                return false;
            const auto ok =
                reinterpret_cast<int(__cdecl*)(int, uint16_t*, int)>(Im3DRenderIndexedPrimitive)(3, indices, used);
            reinterpret_cast<int(__cdecl*)()>(Im3DEnd)();
            return ok != 0;
        };
        const auto shaded = m_Level.ShadeLiberty(vertices, false);
        if (!draw())
            return false;
        m_nShaded += shaded;
        if (m_pReflection)
        {
            const auto reflected = m_Level.ShadeLiberty(vertices, true);
            if (reflected && set(1, uintptr_t(m_pReflection)) && set(8, 0) && set(10, 5) && set(11, 2) &&
                set(12, 1) && set(14, 0) && draw())
                m_nReflections += reflected;
            for (unsigned i = 0; i < std::size(states); ++i)
                set(states[i], saved[i]);
        }
        return true;
    }
} // namespace stories::host
