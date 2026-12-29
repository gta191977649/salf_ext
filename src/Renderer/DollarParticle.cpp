#include "Renderer/DollarParticle.h"
#include "Platform/SA/Addresses.h"
#include "Renderer/Coronas.h"

namespace stories
{
    float CDollarParticle::Random()
    {
        m_nSeed = m_nSeed * 1664525u + 1013904223u;
        return float(m_nSeed >> 8) / 16777216.f;
    }

    bool CDollarParticle::SetEnabled(bool enabled, void* raster)
    {
        // The VCS particle dictionary owns the raster for the life of this game.
        m_pRaster = enabled ? raster : nullptr;
        m_nNext = m_nStep = 0;
        m_Notes.fill({});
        return !enabled || m_pRaster;
    }

    bool CDollarParticle::Emit(u8 count, CVector position, CVector velocity, float spread)
    {
        if (!m_pRaster || !std::isfinite(spread) || !std::isfinite(position.GetLength()) ||
            !std::isfinite(velocity.GetLength()))
            return false;
        bool hit = false;
        const auto ground = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
            sa::addr::FindGroundZFor3DCoord);
        const float z = ground(position.x, position.y, position.z + 1.f, &hit, nullptr);
        // SLUS 0x32F61C and 0x32FD04 use a 50-entry ring and a 4000 ms lifetime.
        for (unsigned i = 0; i < count; ++i)
        {
            auto& note = m_Notes[m_nNext];
            m_nNext = (m_nNext + 1) % m_Notes.size();
            auto jitter = [&] { return spread * (Random() - .5f); };
            note.position = position + CVector{jitter(), jitter(), jitter()};
            note.velocity = velocity;
            note.rotation = Random() * 6.2831853f;
            note.spin = (Random() - .5f) * .4f;
            note.floor = hit ? z + .01f : -std::numeric_limits<float>::infinity();
            note.life = 4000;
        }
        return true;
    }

    void CDollarParticle::Process(unsigned dt)
    {
        if (!m_pRaster)
            return;
        // Run the retail drag and gravity at a fixed rate regardless of SA FPS.
        m_nStep += std::min(dt, 4000u) * 30;
        const unsigned steps = m_nStep / 1000;
        m_nStep %= 1000;
        for (auto& note : m_Notes)
        {
            note.life -= std::min(dt, note.life);
            if (!note.life)
                continue;
            for (unsigned i = 0; i < steps && note.position.z > note.floor; ++i)
            {
                note.velocity = note.velocity * (1.f / 1.4f);
                note.velocity.z -= .03f;
                if (Random() < 1.f / 60.f)
                    note.velocity.z = .7f;
                note.position = note.position + note.velocity;
                note.position.z = std::max(note.position.z, note.floor);
                note.rotation += note.spin;
            }
        }
    }

    void CDollarParticle::Render() const
    {
        CCoronas batch;
        if (!m_pRaster || !batch.Begin(0, true, m_pRaster, true))
            return;
        using RenderFn = void(__cdecl*)(CVector, float, float, u8, u8, u8, int16_t, float, float, u8);
        for (const auto& note : m_Notes)
        {
            CVector screen;
            float scale;
            if (note.life && CCoronas::Project(note.position, screen, scale, true))
                reinterpret_cast<RenderFn>(sa::addr::RenderSpriteAspect)(
                    screen, .4f * scale, .22f * scale, 255, 255, 255, 255, 1.f / screen.z, note.rotation,
                    u8(std::min(255u, note.life)));
        }
    }
} // namespace stories
