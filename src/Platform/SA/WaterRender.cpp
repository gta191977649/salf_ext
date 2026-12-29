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
            if (!booted || !selected || !game || game->m_bStopped || !game->m_pWorld ||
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
            if (!booted || !selected || !game || !game->m_pWorld || game->m_bStopped ||
                !game->m_pWorld->m_Weather.m_bUpdated || *reinterpret_cast<const bool*>(sa::addr::MenuActive))
                return renderWater();

            const float z = CCoronas::CameraPosition().z;
            if (!std::isfinite(z))
                return renderWater();
            auto& colours = *reinterpret_cast<CWeather::Colours*>(sa::addr::CurrentColours);
            game->m_WaterRender.Render(renderWater, game->m_pWorld->m_Weather.m_Current, colours.water[3], z);
        }

        template <TransformFn& Original>
        void* __cdecl OnTransform(CWaterLevel::tVertex* vertices, unsigned count, void* matrix, unsigned flags)
        {
            if (activeWater && vertices && count <= 2048 && !matrix && flags == 1)
                activeWater->Shade({vertices, count});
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
        auto path = fs::path(rootDir) / "models/vcparticle.txd";
        if (auto it = activeMods.find("vcparticle.txd"); it != activeMods.end())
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
        LogLine("WATER dictionary=%s surface=%d wake=%d", path.string().c_str(), !!m_pSurface, !!m_pWake);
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

    void CWaterRender::Render(RenderFn original, const CTimeCycle::Row& row, float& alpha, float cameraZ)
    {
        if (!m_pSurface || activeWater)
            return original();
        auto& surface = *reinterpret_cast<void**>(sa::addr::WaterRaster);
        auto& wake = *reinterpret_cast<void**>(sa::addr::WaterWakeRaster);
        m_Level.SetWaterColour(row, cameraZ);
        const auto oldSurface = std::exchange(surface, m_pSurface);
        const auto oldWake = std::exchange(wake, m_pWake ? m_pWake : wake);
        const float oldAlpha = std::exchange(alpha, float(m_Level.m_nAlpha));
        m_nShaded = 0;
        activeWater = this;
        original();
        activeWater = nullptr;
        alpha = oldAlpha;
        wake = oldWake;
        surface = oldSurface;
        if (!m_bReported && m_nShaded)
        {
            LogLine("WATER surface vertices=%u camera_z=%.3f alpha=%u blend=%u", m_nShaded, cameraZ,
                    unsigned(m_Level.m_nAlpha), unsigned(CWaterLevel::GetBlendAlpha(m_Level.m_nAlpha)));
            m_bReported = true;
        }
    }

    void CWaterRender::Shade(std::span<CWaterLevel::tVertex> vertices)
    {
        // The flush helper is also used by other water effects. Only touch the surface raster.
        auto engine = *reinterpret_cast<uintptr_t*>(sa::addr::RwEngineInstance);
        auto getState = *reinterpret_cast<int(__cdecl**)(int, void*)>(engine + 0x24);
        void* raster = nullptr;
        if (getState(1, &raster) && raster == m_pSurface)
            m_nShaded += m_Level.Shade(vertices);
    }
} // namespace stories::host
