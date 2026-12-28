#include "Renderer/Hud.h"
#include "World/World.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"

namespace vcs
{
    using namespace sa::addr;

    CHud::~CHud()
    {
        for (auto dictionary : {m_pHud, m_pFonts})
            if (dictionary)
                reinterpret_cast<int(__cdecl*)(void*)>(DestroyTxd)(dictionary);
    }

    void CHud::LoadPager()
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
        m_pLetters = load(m_pFonts, "fonts.txd", "pagertext");
        host::LogLine("PAGER loaded sprite=%d font=%d", !!m_pPager, !!m_pLetters);
    }

    void CHud::Process(unsigned dt, bool hidden)
    {
        if (*reinterpret_cast<bool*>(MenuActive))
            return;
        // 0474 reads the pager slide state. An SA mission title can outlive
        // its VCS counterpart and must not stall the script's pager wait.
        if (!m_Pager.Process(dt, hidden))
            return;
        if (!m_bLoaded)
            LoadPager();
        m_PagerTone.PlayEffect(34);
    }

    void CHud::DrawScriptText(CWorld& world)
    {
        if (world.m_Counters.empty() && world.m_DisplayText.empty())
            return;
        const float w = float(*reinterpret_cast<int*>(ScreenWidth));
        const float h = float(*reinterpret_cast<int*>(ScreenHeight));
        auto flag = [](uintptr_t fn, int n) { reinterpret_cast<void(__cdecl*)(int)>(fn)(n); };
        auto print = [&](float x, float y, float sx, float sy, int orient, u32 colour, const std::string& text)
        {
            flag(SetFontStyle, 2);
            flag(SetJustify, 0);
            reinterpret_cast<void(__cdecl*)(int, int)>(SetBackground)(0, 0);
            flag(SetProportional, 1);
            flag(SetOrientation, orient);
            flag(SetEdge, 1);
            flag(SetDropColor, 0xff000000);
            flag(SetFontColor, colour);
            reinterpret_cast<void(__cdecl*)(float, float)>(SetFontScale)(sx * w / 640.f, sy * h / 448.f);
            reinterpret_cast<void(__cdecl*)(float, float, const char*)>(PrintString)(x, y, text.c_str());
        };
        for (auto& [index, counter] : world.m_Counters)
        {
            const int value = world.m_Scripts.m_VM.m_aScriptSpace.at(index).AsInt();
            const float y = h * (.32f + .045f * counter.slot);
            if (counter.type == 1)
            {
                print(.81f * w, y, .36f, .76f, 2, 0xffffffff, counter.text);
                reinterpret_cast<void(__cdecl*)(float, float, int, int, float, int, int, int, unsigned, unsigned)>(
                    DrawBarChart)(w * .82f, y + .008f * h, int(w * .13f), int(h * .017f),
                                  float(std::clamp(value, 0, 100)), 0, 0, 1,
                                  std::bit_cast<u32>(counter.colour), std::bit_cast<u32>(counter.background));
            }
            else
                print(.95f * w, y, .36f, .76f, 2, std::bit_cast<u32>(counter.colour),
                      counter.text + " " + std::to_string(value) +
                          (counter.maximum >= 0 ? "/" + std::to_string(counter.maximum) : ""));
        }
        for (const auto& line : world.m_DisplayText)
        {
            reinterpret_cast<void(__cdecl*)(float)>(SetWrapX)(line.wrap * w / 480.f);
            print(line.x * w / 480.f, line.y * h / 272.f, line.sx, line.sy,
                  line.centred ? 0 : 1, std::bit_cast<u32>(line.colour), line.text);
        }
        world.m_DisplayText.clear();
        reinterpret_cast<void(__cdecl*)()>(DrawFonts)();
        reinterpret_cast<void(__cdecl*)(float)>(SetWrapX)(w);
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
} // namespace vcs
