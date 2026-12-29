#pragma once
#include "Core/Vector.h"

namespace stories
{
    class CDollarParticle
    {
        struct tNote
        {
            CVector position, velocity;
            float floor = 0.f, rotation = 0.f, spin = 0.f;
            unsigned life = 0;
        };
        std::array<tNote, 50> m_Notes{};
        unsigned m_nNext = 0, m_nStep = 0;
        u32 m_nSeed = 1;
        void* m_pRaster = nullptr;
        float Random();

    public:
        bool SetEnabled(bool enabled, void* raster);
        bool Emit(u8 count, CVector position, CVector velocity, float spread);
        void Process(unsigned dt);
        void Render() const;
    };
} // namespace stories
