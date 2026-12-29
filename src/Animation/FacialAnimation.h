#pragma once
#include "Core/Vector.h"
namespace stories
{

    // FAC1 stores the original PS2 weights evaluated in head space at 60 Hz.
    class CFacialAnimation
    {
    public:
        struct Key
        {
            int16_t offset[3], normal[3];
        };
        struct Morph
        {
            void* parent;
            float sphere[4];
            CVector* vertices;
            CVector* normals;
        };
        struct Mesh
        {
            u8 prefix[20];
            u32 vertices, morphCount;
            u8 properties[64];
            Morph* morph;
        };
        static_assert(sizeof(Key) == 12 && sizeof(CVector) == 12 && offsetof(Mesh, morph) == 92);
        std::vector<uint16_t> m_Ids;
        std::vector<CVector> m_Rest, m_RestNormals;
        std::vector<Key> m_Samples;
        u32 m_nVertices = 0, m_nFrames = 0, m_nApplied = 0, m_nLast = ~0u;
        float m_LastFraction = 0.f;
        Mesh* m_pMesh = nullptr;
        void Load(const fs::path& folder, const std::string& name, unsigned frames);
        void Restore();
        void Update(int handle, int model, unsigned index, float fraction);
    };

} // namespace stories
