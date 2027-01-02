#include "Core/GameResources.h"
#include "Renderer/EmpireHud.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include <algorithm>
#include <array>
#include <limits>

namespace stories
{
    using namespace sa::addr;

    CEmpireHud::~CEmpireHud()
    {
        AllowPause(0, false);
        Unload();
    }

    void CEmpireHud::AllowPause(uint64_t owner, bool allow)
    {
        // SA US 0x576BC2 checks CMenuManager + 0x34 while the camera is letterboxed.
        if (!allow && !m_nPauseOwner)
            return;
        auto& enabled = *reinterpret_cast<bool*>(MenuAccessWidescreen);
        if (!m_nPauseOwner)
            m_bPreviousPause = enabled;
        enabled = allow || m_bPreviousPause;
        m_nPauseOwner = allow ? owner : 0;
    }

    void CEmpireHud::Release(uint64_t owner)
    {
        if (!owner)
            return;
        if (m_nPauseOwner == owner)
            AllowPause(owner, false);
        if (m_nHelpOwner == owner)
            m_nHelpOwner = 0;
        if (m_nPanelOwner == owner)
            Clear();
        if (m_nTextureOwner == owner)
            Unload();
    }

    bool CEmpireHud::Load(uint64_t owner)
    {
        if (!m_pTextures)
        {
            auto path = ResourcePath("EMPIRE_HUD");
            if (auto it = host::activeMods.find("emphud.txd"); it != host::activeMods.end())
                path = fs::path(CFileMgr::Lab) / it->second;
            m_pTextures = host::LoadDictionary(path);
            if (!m_pTextures)
                return false;
        }
        m_nTextureOwner = owner;
        return true;
    }

    void CEmpireHud::Unload()
    {
        if (m_pTextures)
        {
            for (auto& [id, panel] : m_Panels)
                std::erase_if(panel.labels, [](const auto& label) { return label.texture != nullptr; });
            reinterpret_cast<int(__cdecl*)(void*)>(DestroyTxd)(m_pTextures);
            m_pTextures = nullptr;
        }
        m_nTextureOwner = 0;
    }

    void CEmpireHud::Clear()
    {
        m_Panels.clear();
        m_nPanelOwner = 0;
    }

    tEmpirePanel* CEmpireHud::Panel(int id, uint64_t owner)
    {
        if (id < 0)
            return nullptr;
        m_nPanelOwner = owner;
        return &m_Panels[id];
    }

    tEmpireLabel* CEmpireHud::Find(int handle)
    {
        for (auto& [id, panel] : m_Panels)
            for (auto& label : panel.labels)
                if (label.handle == handle)
                    return &label;
        return nullptr;
    }

    int CEmpireHud::Add(tEmpirePanel& panel, tEmpireLabel label, const std::string& sprite)
    {
        if (!sprite.empty())
        {
            if (!m_pTextures)
                return -1;
            label.texture =
                reinterpret_cast<void*(__cdecl*)(void*, const char*)>(FindTexture)(m_pTextures, sprite.c_str());
            if (!label.texture)
            {
                host::LogLine("ERROR missing empire texture %s", sprite.c_str());
                return -1;
            }
        }
        if (m_nNextHandle == std::numeric_limits<int>::max())
            return -1;
        label.handle = m_nNextHandle++;
        return panel.labels.emplace_back(std::move(label)).handle;
    }

    void CEmpireHud::Draw(bool widescreen, const std::string& help)
    {
        // SA draws active help even with the radar and player HUD hidden.
        const bool showHelp = widescreen && m_nHelpOwner && !help.empty() &&
                              !*reinterpret_cast<const int*>(HelpMessageState);
        if (m_Panels.empty() && !showHelp)
            return;
        const float w = float(*reinterpret_cast<int*>(ScreenWidth));
        const float h = float(*reinterpret_cast<int*>(ScreenHeight));
        const float sx = w / 480.f, sy = h / 272.f;
        using Rect = std::array<float, 4>;
        auto box = [sx, sy](float x, float y, float width, float height) -> Rect
        { return {x * sx, (y + height) * sy, (x + width) * sx, y * sy}; };
        const auto fill = reinterpret_cast<void(__cdecl*)(const Rect&, const uint32_t&)>(DrawSolidRect);
        const auto draw = reinterpret_cast<void(__thiscall*)(void*, const Rect&, const uint32_t&)>(DrawSpriteRect);
        auto flag = [](uintptr_t fn, int n) { reinterpret_cast<void(__cdecl*)(int)>(fn)(n); };
        auto print = [&](const tEmpireLabel& label, float x, float y)
        {
            flag(SetFontStyle, label.font ? 2 : 1);
            flag(SetJustify, 0);
            reinterpret_cast<void(__cdecl*)(int, int)>(SetBackground)(0, 0);
            flag(SetProportional, 1);
            flag(SetOrientation, label.alignment == 2 ? 0 : label.alignment == 4 ? 2 : 1);
            flag(SetEdge, 1);
            flag(SetDropColor, label.colour & 0xff000000);
            flag(SetFontColor, label.colour);
            reinterpret_cast<void(__cdecl*)(float, float)>(SetFontScale)(.40f * label.scale * w / 640.f,
                                                                         .88f * label.scale * h / 448.f);
            reinterpret_cast<void(__cdecl*)(float, float, const char*)>(PrintString)(x * sx, y * sy,
                                                                                     label.text.c_str());
        };
        // SLUS 0x104BD0 draws panel-local coordinates in the original 480 by 272 space.
        for (auto& [id, panel] : m_Panels)
        {
            if (!panel.visible)
                continue;
            const float x = float(panel.x), y = float(panel.y);
            const float width = float(panel.width), height = float(panel.height);
            if (panel.background >> 24)
                fill(box(x, y, width, height), panel.background);
            if (panel.border >> 24)
            {
                fill(box(x, y, width, 1), panel.border);
                fill(box(x, y + height - 1, width, 1), panel.border);
                fill(box(x, y, 1, height), panel.border);
                fill(box(x + width - 1, y, 1, height), panel.border);
            }
            reinterpret_cast<void(__cdecl*)(float)>(SetWrapX)((x + width) * sx);
            reinterpret_cast<void(__cdecl*)(float)>(SetRightJustifyWrap)(x * sx);
            for (auto& label : panel.labels)
            {
                if (!(label.colour >> 24))
                    continue;
                const float left = x + label.x, top = y + label.y;
                if (label.texture)
                    draw(&label.texture, box(left, top, label.width, label.height), label.colour);
                else
                {
                    const float anchor = label.alignment == 2 ? width * .5f : label.alignment == 4 ? width : 0.f;
                    print(label, left + anchor, top);
                }
            }
        }
        reinterpret_cast<void(__cdecl*)(float)>(SetWrapX)(w);
        reinterpret_cast<void(__cdecl*)(float)>(SetRightJustifyWrap)(0.f);
        if (showHelp)
        {
            tEmpireLabel hint;
            hint.text = help;
            hint.scale = .82f;
            print(hint, 12.f, 15.f);
        }
        reinterpret_cast<void(__cdecl*)()>(DrawFonts)();
    }
} // namespace stories
