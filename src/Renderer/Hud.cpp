#include "Renderer/Hud.h"
#include "Installer/Installer.h"
#include <cstdio>
#include <fstream>
#include "Core/FileMgr.h"
#include "World/World.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"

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
        auto load = [](void*& dictionary, const char* file, const char* name) -> void*
        {
            auto path = fs::path(rootDir) / "models" / file;
            if (auto it = host::activeMods.find(file); it != host::activeMods.end())
                path = fs::path(CFileMgr::Lab) / it->second;
            dictionary = host::LoadDictionary(path);
            if (!dictionary)
                return nullptr;
            return reinterpret_cast<void*(__cdecl*)(void*, const char*)>(FindTexture)(dictionary, name);
        };
        m_pPager = load(m_pHud, "hud.txd", "pager");
        if (m_pHud)
            m_pBinoculars = reinterpret_cast<void*(__cdecl*)(void*, const char*)>(FindTexture)(m_pHud, "binox_128");
        if (!m_pBinoculars)
            host::LogLine("WARNING missing HUD texture binox_128");
        m_pLetters = load(m_pFonts, "fonts.txd", "pagertext");
        if (!LoadGameText())
            host::LogLine("WARNING missing or invalid VCS GameText metrics or texture");
        host::LogLine("PAGER loaded sprite=%d font=%d", !!m_pPager, !!m_pLetters);
    }

    bool CHud::LoadGameText()
    {
        if (!m_pFonts)
            return false;
        auto path = fs::path(rootDir) / "data/fonts.dat";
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

    bool CHud::DrawGameText(std::string_view text, float x, float y, float scale, float wrap,
                             unsigned alignment, uint32_t colour)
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
        using Draw = void(__thiscall*)(void*, const Rect&, const uint32_t&, float, float, float, float, float, float,
                                       float, float);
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

    bool CHud::StartCredits(int id)
    {
        if (id < 0 || id >= 99)
            return false;
        if (!m_bLoaded)
            LoadSprites();
        if (!m_pGameText)
            return false;

        char name[16];
        std::snprintf(name, sizeof name, "CRED%02d", id + 1);
        const auto data = install::SmallFile(fs::path(rootDir) / "text/american.gxt");
        const auto text = install::GxtTable(data, name);
        const float aspect = float(*reinterpret_cast<int*>(ScreenWidth)) >
                                     1.5f * *reinterpret_cast<int*>(ScreenHeight) ? .75f : 1.f;
        std::array<unsigned, 256> widths{};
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
        // Use the centre of DrawGameText's logical viewport at every aspect ratio.
        for (const auto& line : m_Credits.Lines())
        {
            const float y = float(497 + int(line.top) - m_Credits.Scroll());
            if (y > 272.f)
                break;
            if (y >= -14.f)
                DrawGameText(line.text, GameTextWidth * .5f, y, .6f, 440.f, 0, 0xffdcdcdc);
        }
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
        if (world.m_Counters.empty() && world.m_DisplayText.empty() && world.m_OnscreenTimer.index < 0)
            return;
        const float w = float(*reinterpret_cast<int*>(ScreenWidth));
        const float h = float(*reinterpret_cast<int*>(ScreenHeight));
        auto flag = [](uintptr_t fn, int n) { reinterpret_cast<void(__cdecl*)(int)>(fn)(n); };
        auto print = [&](float x, float y, float sx, float sy, int orient, u32 colour, const std::string& text,
                         bool background = false)
        {
            if (world.m_bSecurityCamera && !background &&
                DrawGameText(text, x * 480.f / w, y * 272.f / h, sy * 272.f / 448.f, 480.f, orient, colour))
                return;
            flag(SetFontStyle, 2);
            flag(SetJustify, 0);
            reinterpret_cast<void(__cdecl*)(int, int)>(SetBackground)(int(background), 0);
            flag(SetProportional, 1);
            flag(SetOrientation, orient);
            flag(SetEdge, 1);
            flag(SetDropColor, 0xff000000);
            flag(SetFontColor, colour);
            reinterpret_cast<void(__cdecl*)(float, float)>(SetFontScale)(sx * w / 640.f, sy * h / 448.f);
            reinterpret_cast<void(__cdecl*)(float, float, const char*)>(PrintString)(x, y, text.c_str());
        };
        const auto& timer = world.m_OnscreenTimer;
        const auto& vars = world.m_Scripts.m_VM.m_aScriptSpace;
        if (timer.index >= 0)
        {
            const int seconds = std::max(vars.at(timer.index).AsInt(), 0) / 1000;
            char clock[32];
            std::snprintf(clock, sizeof(clock), " %02d:%02d", seconds / 60, seconds % 60);
            print(.95f * w, .275f * h, .36f, .76f, 2, 0xffffffff, timer.label + clock);
        }
        for (auto& [index, counter] : world.m_Counters)
        {
            const int value = vars.at(index).AsInt();
            const int maximum = counter.maximumIndex >= 0 ? vars.at(counter.maximumIndex).AsInt() : counter.maximum;
            const float y = h * (.32f + .045f * counter.slot);
            if (counter.type == 1)
            {
                const int percent = std::clamp(value, 0, 100);
                static const bool monitor = CFileMgr::HasArgument(" -stories-campaign-test");
                if (monitor)
                {
                    const auto clock = world.m_Scripts.m_VM.m_nClock;
                    struct tCounterSample
                    {
                        uint64_t next = 0;
                        int index = -1;
                        unsigned draws = 0;
                    };
                    static std::array<tCounterSample, 4> counters{};
                    auto& [nextSample, lastIndex, samples] = counters.at(counter.slot);
                    ++samples;
                    if (index != lastIndex || clock >= nextSample || clock + 1000 < nextSample)
                    {
                        world.m_Scripts.m_Log << "TEST counter ms=" << clock << " index=" << index
                                              << " raw=" << value << " percent=" << percent
                                              << " draws=" << samples << "\n" << std::flush;
                        lastIndex = index;
                        nextSample = clock + 1000;
                        samples = 0;
                    }
                }
                print(.81f * w, y, .36f, .76f, 2, 0xffffffff, counter.text);
                reinterpret_cast<void(__cdecl*)(float, float, int, int, float, int, int, int, unsigned, unsigned)>(
                    DrawBarChart)(w * .82f, y + .008f * h, int(w * .13f), int(h * .017f),
                                  float(percent), 0, 0, 1,
                                  std::bit_cast<u32>(counter.colour), std::bit_cast<u32>(counter.background));
            }
            else
                print(.95f * w, y, .36f, .76f, 2, std::bit_cast<u32>(counter.colour),
                      counter.text + " " + std::to_string(value) +
                          (maximum >= 0 ? "/" + std::to_string(maximum) : ""));
        }
        for (const auto& line : world.m_DisplayText)
        {
            if (!line.background && DrawGameText(line.text, line.x, line.y, line.sy, line.wrap,
                                                  line.centred ? 0 : 1, std::bit_cast<u32>(line.colour)))
                continue;
            reinterpret_cast<void(__cdecl*)(float)>(SetWrapX)(line.wrap * w / 480.f);
            print(line.x * w / 480.f, line.y * h / 272.f, line.sx, line.sy,
                  line.centred ? 0 : 1, std::bit_cast<u32>(line.colour), line.text, line.background);
        }
        reinterpret_cast<void(__cdecl*)(int, int)>(SetBackground)(0, 0);
        world.m_DisplayText.clear();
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
        using Draw = void(__thiscall*)(void*, const Rect&, const u32&, float, float, float, float,
                                       float, float, float, float);
        const float w = float(*reinterpret_cast<int*>(ScreenWidth));
        const float h = float(*reinterpret_cast<int*>(ScreenHeight));
        auto rect = [&](float x1, float y1, float x2, float y2) -> Rect
        { return {x1 * w / 480.f, y2 * h / 272.f, x2 * w / 480.f, y1 * h / 272.f}; };
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x)
            {
                const auto box = rect(x * 240.f, y * 136.f, (x + 1) * 240.f, (y + 1) * 136.f);
                const float u = x ? .99f : .01f, v = y ? .99f : .01f;
                reinterpret_cast<Draw>(DrawSpriteUV)(&m_pBinoculars, box, 0xffffffff, u, v, 1.f - u, v,
                                                      u, 1.f - v, 1.f - u, 1.f - v);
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
        const float scale = std::min(*reinterpret_cast<int*>(ScreenHeight) / 448.f,
                                     *reinterpret_cast<int*>(ScreenWidth) / 600.f);
        const float x = 42.5f - m_Pager.Offset();
        const float y = *reinterpret_cast<int*>(HelpMessageState) ? 87.f : 27.f;
        using Rect = std::array<float, 4>;
        using Draw = void(__thiscall*)(void*, const Rect&, const uint32_t&, float, float, float, float, float, float,
                                       float, float);
        auto draw = [=](void* tex, float l, float t, float w, float h, uint32_t color, float u, float v, float r, float b)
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
                draw(m_pLetters, left, y + 14.f, 9.f, 16.f, 0xcd070707,
                     (u + .5f) / 256, (v + .5f) / 256, (u + 14.5f) / 256, (v + 20.5f) / 256);
            }
            left += 9.8f;
        }
    }
} // namespace stories
