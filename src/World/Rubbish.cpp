#include "World/Rubbish.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"

namespace stories
{
    using namespace sa::addr;

    bool CRubbish::LoadTextures(bool lcs)
    {
        auto path = lcs ? fs::path(CFileMgr::LcsGame) / "models/lcparticle.txd"
                        : fs::path(rootDir) / "models/vcparticle.txd";
        if (auto it = host::activeMods.find("vcparticle.txd"); !lcs && it != host::activeMods.end())
            path = fs::path(CFileMgr::Lab) / it->second;
        if (!fs::is_regular_file(path))
            return false;
        m_pDictionary = host::LoadDictionary(path);
        if (!m_pDictionary)
            return false;
        constexpr const char* names[]{"gameleaf01_64", "gameleaf02_64", "newspaper01_64", "newspaper02_64"};
        for (size_t i = 0; i < m_Rasters.size(); ++i)
            m_Rasters[i] =
                reinterpret_cast<void*(__cdecl*)(void*, const char*)>(FindTexture)(m_pDictionary, names[i]);
        return std::all_of(m_Rasters.begin(), m_Rasters.end(), [](void* tex) { return tex != nullptr; });
    }

    CRubbish::~CRubbish()
    {
        if (m_pDictionary)
            reinterpret_cast<int(__cdecl*)(void*)>(DestroyTxd)(m_pDictionary);
    }

    bool CRubbish::SetVisibility(bool show, bool lcs)
    {
        if (show && !m_pDictionary && !LoadTextures(lcs))
            return false;
        if (show && std::find(m_Rasters.begin(), m_Rasters.end(), nullptr) != m_Rasters.end())
            return false;
        m_bVisible = show;
        return true;
    }

    float CRubbish::Random()
    {
        // Keep cosmetic variation independent from the SCM and engine RNG.
        m_nSeed = m_nSeed * 1664525u + 1013904223u;
        return float(m_nSeed >> 8) / 16777216.f;
    }

    void CRubbish::Process(CVector center, unsigned dt)
    {
        // SA's CRubbish::SetVisibility is empty. Project the Stories leaf and paper
        // rasters onto real road surfaces using the native translucent decal queue.
        using Project = void(__cdecl*)(u8, void*, const CVector&, float, float, float, float, int16_t, u8, u8, u8,
                                       float, bool, float, void*, bool);
        float drift = std::min(dt, 100u) * .001f * std::clamp(*reinterpret_cast<float*>(Wind), 0.f, 1.f);
        for (size_t i = 0; i < m_Sheets.size(); ++i)
        {
            auto& sheet = m_Sheets[i];
            auto& pos = sheet.position;
            if (sheet.remaining <= dt || (pos - center).GetLength() > 25.f)
            {
                float angle = Random() * 6.283185f, radius = 9.f + 10.f * Random();
                pos = center + CVector{std::sin(angle) * radius, std::cos(angle) * radius, 0};
                bool hit = false;
                u8* entity = nullptr;
                float z = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
                    FindGroundZFor3DCoord)(pos.x, pos.y, pos.z + 2.f, &hit, &entity);
                if (!hit || std::abs(z - center.z) > 4.f)
                {
                    sheet.remaining = 0;
                    continue;
                }
                pos.z = z + .35f;
                sheet.remaining = 6000 + unsigned(Random() * 8000);
                sheet.angle = angle;
            }
            else
                sheet.remaining -= dt;
            pos.x += drift;
            pos.y += drift * .45f;
            sheet.angle += drift * .7f;
            const float extent = i % 4 < 2 ? .1f : .19f;
            float x = std::cos(sheet.angle) * extent, y = std::sin(sheet.angle) * extent;
            reinterpret_cast<Project>(StoreShadow)(1, m_Rasters[i % 4], pos, x, y, y, -x, 175, 160, 160, 160, .85f,
                                                   false, 1.f, nullptr, false);
        }
    }
} // namespace stories
