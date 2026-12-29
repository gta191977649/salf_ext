#include "Platform/SA/Addresses.h"
#include "Animation/FacialAnimation.h"
#include <windows.h>
namespace stories
{
    void CFacialAnimation::Load(const fs::path& folder, const std::string& name, unsigned frames)
    {
        std::ifstream f(folder / (name + ".bin"), std::ios::binary);
        u32 h[6];
        Require(f.read((char*)h, sizeof h) && !memcmp(h, "FAC1", 4) && h[1] && h[1] < 65536 &&
                    h[2] && h[2] <= std::min(4096u, h[1]) && h[3] == frames && frames <= 36001 &&
                    h[4] == 60 && h[5] == 262144 &&
                    fs::file_size(folder / (name + ".bin")) == sizeof h + h[2] * (14ull + frames * sizeof(Key)),
                "bad face header");
        m_nVertices = h[1];
        m_nFrames = h[3];
        m_Ids.resize(h[2]);
        m_Rest.resize(h[2]);
        m_Samples.resize(h[2] * m_nFrames);
        Require(f.read((char*)m_Ids.data(), m_Ids.size() * 2) &&
                    f.read((char*)m_Rest.data(), m_Rest.size() * sizeof(CVector)) &&
                    f.read((char*)m_Samples.data(), m_Samples.size() * sizeof(Key)) && f.peek() == EOF,
                "face data mismatch");
        for (size_t i = 0; i < m_Ids.size(); ++i)
            Require(m_Ids[i] < m_nVertices && (!i || m_Ids[i - 1] < m_Ids[i]) &&
                        std::isfinite(m_Rest[i].GetLength()) && m_Rest[i].GetLength() < 4.f,
                    "invalid face vertex");
        m_pMesh = nullptr;
        m_nLast = ~0u;
        m_nApplied = 0;
    }

    void CFacialAnimation::Restore()
    {
        // SA may share the streamed geometry with the following shot or scene.
        auto g = m_pMesh;
        if (!g)
            return;
        auto lock = reinterpret_cast<Mesh*(__cdecl*)(Mesh*, int)>(sa::addr::GeometryLock);
        auto unlock = reinterpret_cast<Mesh*(__cdecl*)(Mesh*)>(sa::addr::GeometryUnlock);
        Require(lock(g, 0x06) == g, "face reset lock");
        for (size_t i = 0; i < m_Ids.size(); ++i)
        {
            g->morph->vertices[m_Ids[i]] = m_Rest[i];
            g->morph->normals[m_Ids[i]] = m_RestNormals[i];
        }
        Require(unlock(g) == g, "face reset unlock");
        m_pMesh = nullptr;
    }

    void CFacialAnimation::Update(int handle, int model, unsigned index, float fraction)
    {
        if (index == m_nLast && fraction == m_LastFraction)
            return;
        Require(index < m_nFrames, "bad facial frame");
        auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(handle);
        Require(ped && *reinterpret_cast<short*>(ped + 0x22) == model, "wrong facial actor");
        auto clump = *reinterpret_cast<void**>(ped + 0x18);
        Require(clump, "office clump not loaded");
        auto atom = reinterpret_cast<u8*(__cdecl*)(void*)>(sa::addr::GetFirstAtomic)(clump);
        Require(atom, "office atomic not loaded");
        auto g = *reinterpret_cast<Mesh**>(atom + 24);
        Require(g && g->vertices == m_nVertices && g->morphCount == 1 && g->morph && g->morph->parent == g &&
                    g->morph->vertices && g->morph->normals,
                "unexpected facial mesh");
        if (!m_pMesh)
        {
            for (size_t i = 0; i < m_Ids.size(); ++i)
                Require((g->morph->vertices[m_Ids[i]] - m_Rest[i]).GetLength() < .0001f, "face point order");
            m_RestNormals.clear();
            for (auto id : m_Ids)
                m_RestNormals.push_back(g->morph->normals[id]);
            m_pMesh = g;
        }
        Require(g == m_pMesh, "office mesh changed");
        auto lock = reinterpret_cast<Mesh*(__cdecl*)(Mesh*, int)>(sa::addr::GeometryLock);
        auto unlock = reinterpret_cast<Mesh*(__cdecl*)(Mesh*)>(sa::addr::GeometryUnlock);
        Require(lock(g, 0x06) == g, "face vertex lock");
        const Key* keys = m_Samples.data() + size_t(index) * m_Ids.size();
        const Key* next = index + 1 < m_nFrames ? keys + m_Ids.size() : keys;
        for (size_t i = 0; i < m_Ids.size(); ++i)
        {
            auto mix = [fraction](const int16_t* a, const int16_t* b)
            {
                return CVector{a[0] + (b[0] - a[0]) * fraction, a[1] + (b[1] - a[1]) * fraction,
                               a[2] + (b[2] - a[2]) * fraction};
            };
            auto j = m_Ids[i];
            g->morph->vertices[j] = m_Rest[i] + mix(keys[i].offset, next[i].offset) * (1.f / 262144.f);
            auto normal = mix(keys[i].normal, next[i].normal);
            g->morph->normals[j] = normal * (1.f / std::max(normal.GetLength(), 1.f));
        }
        Require(unlock(g) == g, "face vertex unlock");
        m_nLast = index;
        m_LastFraction = fraction;
        m_nApplied++;
    }
} // namespace stories
