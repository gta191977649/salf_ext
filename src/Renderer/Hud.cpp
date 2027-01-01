#include "Core/GameResources.h"
#include "Renderer/Hud.h"
#include "Installer/Installer.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include "Core/FileMgr.h"
#include "World/World.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/TxdStore.h"

namespace stories
{
    using namespace sa::addr;

    constexpr float GameTextWidth = 480.f;

    CHud::~CHud()
    {
        for (auto dictionary : {m_pHud, m_pFonts})
            if (dictionary)
                reinterpret_cast<int(__cdecl*)(void*)>(DestroyTxd)(dictionary);
    }

    void CHud::LoadSprites()
    {
        m_bLoaded = true;
        const auto& manifest = CGameResources::Active().m_Manifest;
        if (manifest.m_Story == eStory::LCS)
        {
            if (const auto* hud = manifest.Find("HUD"))
                m_pHud = host::LoadDictionary(hud->absolute);
            return;
        }
        auto load = [](void*& dictionary, const char* file, const char* name) -> void*
        {
            auto path = ResourcePath(std::string_view(file) == "hud.txd" ? "HUD" : "FONT_TXD");
            if (auto it = host::activeMods.find(file); it != host::activeMods.end())
                path = fs::path(CFileMgr::Lab) / it->second;
            dictionary = host::LoadDictionary(path);
            if (!dictionary)
                return nullptr;
            return reinterpret_cast<void*(__cdecl*)(void*, const char*)>(FindTexture)(dictionary, name);
        };
        m_pPager = load(m_pHud, "hud.txd", "pager");
        if (m_pHud)
            m_pBinoculars =
                reinterpret_cast<void*(__cdecl*)(void*, const char*)>(FindTexture)(m_pHud, "binox_128");
        if (!m_pBinoculars)
            host::LogLine("WARNING missing HUD texture binox_128");
        m_pLetters = load(m_pFonts, "fonts.txd", "pagertext");
        if (!LoadGameText())
            host::LogLine("WARNING missing or invalid VCS GameText metrics or texture");
        host::LogLine("PAGER loaded sprite=%d font=%d", !!m_pPager, !!m_pLetters);
    }

    bool CHud::DrawWeaponIcon(CWorld& world, void* player, int ammoX, int& ammoY, float alpha)
    {
        const auto ped = static_cast<const u8*>(player);
        if (!ped || ped[PedActiveWeaponSlot] >= 13)
            return false;
        const int slot = ped[PedActiveWeaponSlot];
        const int type = *reinterpret_cast<const int*>(ped + PedWeapons + slot * WeaponSize);
        void* texture = nullptr;
        int visual = 0;
        const auto& models = world.m_ModelInfo;
        const auto handle = reinterpret_cast<int(__cdecl*)(const void*)>(GetPedReference)(ped);
        const int source = models.WeaponSource(handle, type, slot);
        const bool remote = type == 16 && source == 13;
        if (!type || remote)
        {
            if (!m_bLoaded)
                LoadSprites();
            if (m_pHud)
                texture = reinterpret_cast<void*(__cdecl*)(void*, const char*)>(FindTexture)(
                    m_pHud, remote ? "gren_rem" : "fist");
            visual = remote ? -1 : 0;
        }
        else if (type > 0)
        {
            visual = models.WeaponVisual(source);
            if (visual >= CModelBindings::ExtendedStart)
                texture = host::CTxdStore::WeaponIcon(visual);
        }
        if (!texture)
            return visual >= CModelBindings::ExtendedStart; // Do not flash the SA donor while streaming.
        // Fit the visible Stories frame to the current HUD. SA supplies the
        // weapon origin and the centered ammo baseline in two adjacent calls.
        // Use the mounted raster's border and aspect, including replacements.
        auto& frame = m_IconFrames.try_emplace(visual).first->second;
        if (!frame.width)
            frame = host::CTxdStore::MeasureIcon(texture);
        if (!frame.width || ammoX <= m_nWeaponX || ammoY <= m_nWeaponY)
            return false;
        const float margin = float(std::min({frame.left, frame.top, frame.width - frame.right,
                                            frame.height - frame.bottom}));
        const float pixel = 2.f * (ammoX - m_nWeaponX) / (frame.right - frame.left + 2.f * margin);
        const float left = ammoX - (frame.left + frame.right) * .5f * pixel;
        const float height = (frame.bottom - frame.top) * pixel;
        const float inset = std::max(0.f, (height - (ammoY - m_nWeaponY)) * .5f);
        const int top = m_nClockTop > 0 ? m_nClockTop : int(std::lround(m_nWeaponY + inset));
        const int bottom = m_nHealthBottom > ammoY ? m_nHealthBottom : int(std::lround(top + height));
        if (m_nIconModel != visual)
        {
            host::LogLine("HUD weapon source=%d model=%d top=%d bottom=%d clock=%d health=%d", source, visual,
                          top, bottom, m_nClockTop, m_nHealthBottom);
            m_nIconModel = visual;
        }
        // Snap the two opaque edges first, then expand the quad to include
        // the measured transparent padding. Keep ammo inside the lower strip.
        const float vertical = float(bottom - top) / (frame.bottom - frame.top);
        // D3D9 samples at integer pixel centres. Put the measured alpha
        // transitions halfway between the inside and outside scanlines.
        const float textureTop = top - .5f - frame.top * vertical;
        ammoY += int(std::lround(bottom - (m_nWeaponY + 2.f * inset + height)));
        const std::array<float, 4> rect{left, textureTop + frame.height * vertical, left + frame.width * pixel,
                                        textureTop};
        const uint32_t colour = 0xFFFFFFu | (uint32_t(std::clamp(alpha, 0.f, 255.f)) << 24);
        using Draw = void(__thiscall*)(void*, const std::array<float, 4>&, const uint32_t&,
                                       float, float, float, float, float, float, float, float);
        reinterpret_cast<Draw>(DrawSpriteUV)(&texture, rect, colour, 0, 0, 1, 0, 0, 1, 1, 1);
        return true;
    }

    bool CHud::LoadGameText()
    {
        if (!m_pFonts)
            return false;
        auto path = ResourcePath("FONTS");
        if (auto it = host::activeMods.find("fonts.dat"); it != host::activeMods.end())
            path = fs::path(CFileMgr::Lab) / it->second;
        std::ifstream input(path, std::ios::binary);
        for (unsigned i = 0; i < 195; ++i)
        {
            tGlyph g{};
            if (!input.read(reinterpret_cast<char*>(&g), sizeof(g)) || g.code >= m_aGlyphs.size() ||
                m_aGlyphs[g.code].height || g.advance <= 0 || !g.height || g.v + g.height > 256 ||
                g.left + g.advance + g.right <= 0 || g.u + g.left + g.advance + g.right > 256)
                return false;
            m_aGlyphs[g.code] = g;
        }
        if (input.peek() != std::char_traits<char>::eof() || !m_aGlyphs['?'].height)
            return false;
        m_pGameText = reinterpret_cast<void*(__cdecl*)(void*, const char*)>(FindTexture)(m_pFonts, "gametext");
        if (m_pGameText)
            host::LogLine("HUD GameText texture=gametext glyphs=195");
        return m_pGameText != nullptr;
    }

    bool CHud::DrawGameText(std::string_view text, float x, float y, float scale, float wrap, unsigned alignment,
                            uint32_t colour)
    {
        if (!m_bLoaded)
            LoadSprites();
        // Leave rich text and controller symbols to the existing token renderer.
        if (!m_pGameText || text.find('~') != text.npos || text.find('\n') != text.npos)
            return false;
        if (!(colour >> 24) || !(scale > 0.f))
            return true;

        // SLUS 0x31CE48 selects font 1. Only the vertical scale is passed to
        // CFont. 0x2616F4 uses the glyph bearings and 0x2619C8 advances the pen.
        const float w = float(*reinterpret_cast<int*>(ScreenWidth));
        const float h = float(*reinterpret_cast<int*>(ScreenHeight));
        const float sx = w / GameTextWidth, sy = h / 272.f;
        const float aspect = w / h > 1.5f ? .75f : 1.f;
        const float unit = scale * aspect;
        auto glyph = [&](unsigned char ch) -> const tGlyph&
        { return m_aGlyphs[ch].height ? m_aGlyphs[ch] : m_aGlyphs['?']; };
        auto advance = [&](unsigned char ch) { return std::ceil(glyph(ch).advance * unit); };
        float width = 0;
        for (unsigned char ch : text)
            width += advance(ch);
        if (alignment == 1 && width > wrap - x)
            return false;
        float pen = x - (alignment == 0 ? width / 2.f : alignment == 2 ? width : 0.f);
        pen = std::max(0.f, std::min(pen, GameTextWidth - width));
        using Rect = std::array<float, 4>;
        using Draw = void(__thiscall*)(void*, const Rect&, const uint32_t&, float, float, float, float, float,
                                       float, float, float);
        for (unsigned char ch : text)
        {
            const auto& g = glyph(ch);
            if (ch != ' ')
            {
                const float pixels = g.left + g.advance + g.right;
                const float l = pen - g.left * unit;
                const Rect rect{l * sx, (y + scale * g.height) * sy, (l + pixels * unit) * sx, y * sy};
                const float u = (g.u + .5f) / 256.f, v = (g.v + .5f) / 256.f;
                const float r = (g.u + pixels - .5f) / 256.f, b = (g.v + g.height - .5f) / 256.f;
                reinterpret_cast<Draw>(DrawSpriteUV)(&m_pGameText, rect, colour, u, v, r, v, u, b, r, b);
            }
            pen += advance(ch);
        }
        return true;
    }

    namespace
    {
        // LCS uses SA's installed fonts. Keep measurement and rendering on
        // the same scale and leave the host's CFontDetails intact.
        class CCreditFont
        {
        public:
            explicit CCreditFont(float width, float height)
            {
                std::memcpy(m_Saved.data(), reinterpret_cast<const void*>(FontDetails), m_Saved.size());
                auto flag = [](uintptr_t fn, int n) { reinterpret_cast<void(__cdecl*)(int)>(fn)(n); };
                flag(SetFontStyle, 2);
                flag(SetJustify, 0);
                flag(SetProportional, 1);
                flag(SetOrientation, 0);
                flag(SetEdge, 1);
                flag(SetDropColor, 0xff000000);
                flag(SetFontColor, 0xffdcdcdc);
                reinterpret_cast<void(__cdecl*)(int, int)>(SetBackground)(0, 0);
                reinterpret_cast<void(__cdecl*)(float)>(SetCentreSize)(width);
                reinterpret_cast<void(__cdecl*)(float, float)>(SetFontScale)(.6f * width / 640.f, .7f * height / 272.f);
            }

            ~CCreditFont()
            {
                std::memcpy(reinterpret_cast<void*>(FontDetails), m_Saved.data(), m_Saved.size());
            }

        private:
            std::array<u8, FontDetailsSize> m_Saved;
        };
    } // namespace

    bool CHud::StartCredits(int id)
    {
        if (id < 0 || id >= 99)
            return false;
        char name[16];
        std::snprintf(name, sizeof name, "CRED%02d", id + 1);
        const auto data = install::SmallFile(ResourcePath("GAME_TEXT"));
        const auto text = install::GxtTable(data, name);
        std::array<unsigned, 256> widths{};
        if (CGameResources::Active().m_Manifest.m_Story == eStory::LCS)
        {
            // SLUS-21423 0x2EB5F8 wraps at 400 units. 0x2EB720 selects
            // scales 0.6 and 0.7. CFont indexes letters relative to space.
            CCreditFont font(GameTextWidth, 272.f);
            auto measure = reinterpret_cast<float(__cdecl*)(u8)>(GetCharacterSize);
            for (unsigned c = 32; c < 127; ++c)
                widths[c] = unsigned(std::ceil(measure(u8(c - 32))));
            return m_Credits.Start(text, unsigned(id + 1), widths, 14);
        }
        if (!m_bLoaded)
            LoadSprites();
        if (!m_pGameText)
            return false;
        const float aspect =
            float(*reinterpret_cast<int*>(ScreenWidth)) > 1.5f * *reinterpret_cast<int*>(ScreenHeight) ? .75f
                                                                                                       : 1.f;
        for (size_t i = 0; i < widths.size(); ++i)
        {
            const auto& g = m_aGlyphs[i].height ? m_aGlyphs[i] : m_aGlyphs['?'];
            widths[i] = unsigned(std::ceil(g.advance * .6f * aspect));
        }
        return m_Credits.Start(text, unsigned(id + 1), widths, unsigned(std::round(m_aGlyphs['A'].height * .6f)));
    }

    void CHud::DrawCredits()
    {
        if (!m_Credits.IsActive())
            return;
        const bool lcs = CGameResources::Active().m_Manifest.m_Story == eStory::LCS;
        const float w = float(*reinterpret_cast<int*>(ScreenWidth));
        const float h = float(*reinterpret_cast<int*>(ScreenHeight));
        std::optional<CCreditFont> font;
        if (lcs)
            font.emplace(w, h);
        // Use the centre of DrawGameText's logical viewport at every aspect ratio.
        for (const auto& line : m_Credits.Lines())
        {
            const float y = float(497 + int(line.top) - m_Credits.Scroll());
            if (y > 272.f)
                break;
            if (y < -14.f)
                continue;
            if (lcs)
                reinterpret_cast<void(__cdecl*)(float, float, const char*)>(PrintString)(
                    w * .5f, y * h / 272.f, line.text.c_str());
            else
                DrawGameText(line.text, GameTextWidth * .5f, y, .6f, 440.f, 0, 0xffdcdcdc);
        }
        if (lcs)
            reinterpret_cast<void(__cdecl*)()>(DrawFonts)();
    }

    void CHud::Process(unsigned dt, bool hidden)
    {
        if (*reinterpret_cast<bool*>(MenuActive))
            return;
        if (m_Credits.IsActive())
        {
            // Credits keep accepting Start and Cross while the actor is locked.
            const auto pad = reinterpret_cast<const short*>(sa::addr::PadState);
            if (pad[12] && !pad[24 + 12])
                m_Credits.Stop();
            else
                m_Credits.Process(dt, pad[16] != 0);
        }
        // 0474 reads the pager slide state. An SA mission title can outlive
        // its VCS counterpart and must not stall the script's pager wait.
        if (!m_Pager.Process(dt, hidden))
            return;
        if (!m_bLoaded)
            LoadSprites();
        m_PagerTone.PlayEffect(34);
    }

    void CHud::DrawScriptText(CWorld& world)
    {
        if (world.m_DisplayText.empty())
            return;
        const float w = float(*reinterpret_cast<int*>(ScreenWidth));
        const float h = float(*reinterpret_cast<int*>(ScreenHeight));
        auto flag = [](uintptr_t fn, int n) { reinterpret_cast<void(__cdecl*)(int)>(fn)(n); };
        for (const auto& line : world.m_DisplayText)
        {
            // GAME.DTZ 0x4CB0C0 orders FancyText, GameText, BigText and
            // PagerText. Map to SA Gothic, Menu, Pricedown and Subtitles.
            constexpr int fonts[] = {0, 2, 3, 1};
            flag(SetFontStyle, fonts[line.font]);
            // SLUS 0x31CE84 applies left, then right, then centre. Its right
            // edge is the wrap coordinate, whereas SA anchors right at print X.
            const bool centred = line.HasFlag(tScriptText::Centre);
            const bool right = line.HasFlag(tScriptText::Right) && !centred;
            flag(SetJustify, line.HasFlag(tScriptText::Justify) && !centred && !right);
            reinterpret_cast<void(__cdecl*)(int, int)>(SetBackground)(line.HasFlag(tScriptText::Background), 0);
            flag(SetProportional, !line.HasFlag(tScriptText::FixedWidth));
            flag(SetOrientation, centred ? 0 : right ? 2 : 1);
            if (right)
                reinterpret_cast<void(__cdecl*)(float)>(SetRightJustifyWrap)(line.x * w / 480.f);
            flag(SetEdge, 1);
            flag(SetDropColor, 0xff000000);
            flag(SetFontColor, std::bit_cast<int>(line.colour));
            reinterpret_cast<void(__cdecl*)(float)>(SetWrapX)(line.wrap * w / 480.f);
            reinterpret_cast<void(__cdecl*)(float, float)>(SetFontScale)(line.sx * w / 640.f, line.sy * h / 448.f);
            reinterpret_cast<void(__cdecl*)(float, float, const char*)>(PrintString)(
                (right ? line.wrap : line.x) * w / 480.f, line.y * h / 272.f, line.text.c_str());
        }
        flag(SetJustify, 0);
        flag(SetOrientation, 1);
        reinterpret_cast<void(__cdecl*)(float)>(SetRightJustifyWrap)(0.f);
        reinterpret_cast<void(__cdecl*)(int, int)>(SetBackground)(0, 0);
        reinterpret_cast<void(__cdecl*)()>(DrawFonts)();
        reinterpret_cast<void(__cdecl*)(float)>(SetWrapX)(w);
    }

    void CHud::DrawBinoculars()
    {
        if (!m_nBinocularOwner)
            return;
        if (!m_bLoaded)
            LoadSprites();
        if (!m_pBinoculars)
            return;

        // SLUS 0x32375C selects HUD sprite 71 (binox_128) even for a fixed camera.
        // The texture contains the top left quarter of the mask.
        using Rect = std::array<float, 4>;
        using Draw = void(__thiscall*)(void*, const Rect&, const u32&, float, float, float, float, float, float,
                                       float, float);
        const float w = float(*reinterpret_cast<int*>(ScreenWidth));
        const float h = float(*reinterpret_cast<int*>(ScreenHeight));
        auto rect = [&](float x1, float y1, float x2, float y2) -> Rect
        { return {x1 * w / 480.f, y2 * h / 272.f, x2 * w / 480.f, y1 * h / 272.f}; };
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x)
            {
                const auto box = rect(x * 240.f, y * 136.f, (x + 1) * 240.f, (y + 1) * 136.f);
                const float u = x ? .99f : .01f, v = y ? .99f : .01f;
                reinterpret_cast<Draw>(DrawSpriteUV)(&m_pBinoculars, box, 0xffffffff, u, v, 1.f - u, v, u, 1.f - v,
                                                     1.f - u, 1.f - v);
            }
        // The compass marks the closest 45-degree bearing on a 40-degree scale.
        const auto fill = reinterpret_cast<void(__cdecl*)(const Rect&, const u32&)>(DrawSolidRect);
        fill(rect(140, 27, 340, 29), 0x6400dc00);
        for (int i = 0; i <= 8; ++i)
        {
            const float x = 140.f + 25.f * i;
            fill(rect(x, i % 2 ? 23 : 18, x + 1.f, i % 2 ? 33 : 38), 0x6400dc00);
        }
        const float angle = *reinterpret_cast<const float*>(CameraHeading) * 57.2957795f;
        const float delta = std::remainder(angle, 45.f);
        if (std::abs(delta) < 20.f)
        {
            const float x = 240.f + 5.f * delta;
            fill(rect(x - 2.f, 18, x + 2.f, 38), 0x9600dc00);
        }
    }

    void CHud::DrawPager()
    {
        if (!m_pPager || !m_pLetters || m_Pager.Offset() >= CPager::HiddenOffset)
            return;
        // US SA CSprite2d contains one borrowed RwTexture*. CRect stores
        // left, bottom, right, top. Keep square pixels on widescreen monitors.
        const float scale =
            std::min(*reinterpret_cast<int*>(ScreenHeight) / 448.f, *reinterpret_cast<int*>(ScreenWidth) / 600.f);
        const float x = 42.5f - m_Pager.Offset();
        const float y = *reinterpret_cast<int*>(HelpMessageState) ? 87.f : 27.f;
        using Rect = std::array<float, 4>;
        using Draw = void(__thiscall*)(void*, const Rect&, const uint32_t&, float, float, float, float, float,
                                       float, float, float);
        auto draw =
            [=](void* tex, float l, float t, float w, float h, uint32_t color, float u, float v, float r, float b)
        {
            const Rect rect{l * scale, (t + h) * scale, (l + w) * scale, t * scale};
            reinterpret_cast<Draw>(DrawSpriteUV)(&tex, rect, color, u, v, r, v, u, b, r, b);
        };
        draw(m_pPager, x, y, 170.5f, 75.f, 0xffffffff, 0, 0, 1, 1);
        float left = x + 17.f;
        // Original 256 x 256 pagertext atlas, 16 columns with 15 x 21 ink.
        for (unsigned char ch : m_Pager.Display())
        {
            if (ch > ' ')
            {
                unsigned index = (ch < 208 ? ch : '?') - ' ';
                float u = float(index % 16 * 16), v = float(index / 16 * 22);
                draw(m_pLetters, left, y + 14.f, 9.f, 16.f, 0xcd070707, (u + .5f) / 256, (v + .5f) / 256,
                     (u + 14.5f) / 256, (v + 20.5f) / 256);
            }
            left += 9.8f;
        }
    }
} // namespace stories
