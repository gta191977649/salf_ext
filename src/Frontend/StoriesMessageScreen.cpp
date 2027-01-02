#include "Frontend/StoriesMessageScreen.h"
#include "Frontend/Frontend.h"
#include "Debug/Probe.h"
#include "Platform/SA/FileDialogCursor.h"
#include <commdlg.h>

namespace stories::host::setup
{
    namespace
    {
        constexpr float buttonY = 342.f;
        constexpr float ButtonX(bool single, int index)
        {
            return single ? 320.f : index ? 381.f : 259.f;
        }

        // SmallMessageScreen uses FONT_SUBTITLES and ALIGN_CENTER. Draw in the
        // current menu pass so NO_PAK cannot start a standard game on RETURN.
        void Render(const char* heading, const char* const* lines, int count, int choice, bool single)
        {
            const auto dev = *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
            const float w = float(*reinterpret_cast<int*>(sa::addr::ScreenWidth));
            const float h = float(*reinterpret_cast<int*>(sa::addr::ScreenHeight));
            if (!dev || w <= 0 || h <= 0)
                return;
            dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff000000, 1, 0);
            auto* font = reinterpret_cast<void*>(sa::addr::FontDetails);
            unsigned char saved[sa::addr::FontDetailsSize];
            memcpy(saved, font, sizeof saved);
            auto flag = [](uintptr_t fn, unsigned n) { reinterpret_cast<void(__cdecl*)(unsigned)>(fn)(n); };
            reinterpret_cast<void(__cdecl*)(bool, bool)>(sa::addr::SetBackground)(false, false);
            flag(sa::addr::SetFontStyle, 1);
            flag(sa::addr::SetJustify, 0);
            flag(sa::addr::SetProportional, 1);
            flag(sa::addr::SetOrientation, 0);
            flag(sa::addr::SetEdge, 0);
            flag(sa::addr::SetDropShadowPosition, 0);
            reinterpret_cast<void(__cdecl*)(float)>(sa::addr::SetCentreSize)(w);
            const float sx = std::min(w / 640.f, h / 360.f);
            const float sy = h / 448.f;
            auto line = [&](float x, float y, float size, const char* text, unsigned colour)
            {
                const auto scale = reinterpret_cast<void(__cdecl*)(float, float)>(sa::addr::SetFontScale);
                flag(sa::addr::SetFontColor, colour);
                scale(sx * size, sy * size / .56f);
                const float width = reinterpret_cast<float(__cdecl*)(const char*, bool, bool)>(
                    sa::addr::GetStringWidth)(text, true, false);
                if (width > w * .90f)
                    scale(sx * size * .90f * w / width, sy * size / .56f);
                reinterpret_cast<void(__cdecl*)(float, float, const char*)>(sa::addr::PrintString)(
                    w * .5f + (x - 320.f) * sx, y * sy, text);
            };
            constexpr unsigned grey = 0xffd2d2d2;
            line(320, count ? single ? 63 : 107 : 200, .56f, heading, grey);
            const float top = single ? 113 : 170;
            for (int i = 0; i < count; ++i)
                if (lines[i])
                    line(320, top + i * (single ? 18.f : 23.f), single ? .44f : .52f, lines[i], grey);
            if (choice >= 0)
                for (int i = 0; i < (single ? 1 : 2); ++i)
                    line(ButtonX(single, i), buttonY, .53f,
                         single ? "[ I Acknowledged ]"
                         : i    ? "[ Back ]"
                                : "[ Browse ]",
                         choice == i ? 0xffffffff : 0xff999999);
            reinterpret_cast<void(__cdecl*)()>(sa::addr::DrawFonts)();
            memcpy(font, saved, sizeof saved);
        }
    } // namespace

    void CStoriesMessageScreen::Show(eStoriesMessage message, bool liberty)
    {
        *this = {};
        m_Message = message;
        m_bCursor = menu[sa::addr::DisplayMouse] != 0;
        m_bLiberty = liberty;
        LogLine("STORIES prompt=%s title=%s",
                message == eStoriesMessage::Disclaimer ? "Disclaimer"
                : message == eStoriesMessage::Missing  ? "Missing"
                                                       : "Invalid",
                liberty ? "LCS" : "VCS");
    }

    eStoriesAction CStoriesMessageScreen::Process()
    {
        if (m_bBrowsing)
            return eStoriesAction::None;
        const bool single = m_Message == eStoriesMessage::Disclaimer;
        const auto pad = reinterpret_cast<const int16_t*>(sa::addr::PadState);
        const bool accept = Down(VK_RETURN) || pad[16] || probe::MessageInput(m_nFrames, single);
        const bool back = Down(VK_ESCAPE) || Down(VK_RBUTTON) || pad[15] || pad[17];
        const bool move =
            Down(VK_LEFT) || Down(VK_RIGHT) || Down(VK_TAB) || pad[10] || pad[11] || std::abs(pad[0]) > 64;
        const bool left = Down(VK_LBUTTON);
        auto field = [](unsigned offset) { return *reinterpret_cast<const int*>(menu + offset); };
        const int x = field(sa::addr::MouseWinX), y = field(sa::addr::MouseWinY);
        const bool moved = m_nX >= 0 && (m_nX != x || m_nY != y);
        m_nX = x;
        m_nY = y;
        if (m_bWaitRelease || !m_nFrames)
        {
            m_bWaitRelease = accept || back || move || left;
            m_Mouse.Reset(left);
            return eStoriesAction::None;
        }
        m_bWaitRelease = accept || back || move;
        if (back)
            return eStoriesAction::Back;
        if (move && !single)
            m_nChoice ^= 1;
        if (move || accept)
            m_bCursor = false;
        const float w = float(*reinterpret_cast<int*>(sa::addr::ScreenWidth));
        const float h = float(*reinterpret_cast<int*>(sa::addr::ScreenHeight));
        int hit = -1;
        if (h > 0 && w > 0 && std::abs(y * 448.f / h - buttonY - 10.f) <= 14.f)
            for (int i = 0; i < (single ? 1 : 2); ++i)
                if (std::abs((x - .5f * w) / std::min(w / 640.f, h / 360.f) + 320.f - ButtonX(single, i)) <
                    (single ? 86.f : 51.f))
                    hit = i;
        if (moved || left)
        {
            m_bCursor = true;
            if (hit >= 0)
                m_nChoice = hit;
        }
        if (!m_Mouse.Click(hit, left) && !accept)
            return eStoriesAction::None;
        return single ? eStoriesAction::Acknowledge : m_nChoice ? eStoriesAction::Back : eStoriesAction::Browse;
    }

    std::filesystem::path CStoriesMessageScreen::Browse()
    {
        std::wstring path(32768, L'\0');
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof dialog;
        dialog.hwndOwner = GetActiveWindow();
        dialog.lpstrFile = path.data();
        dialog.nMaxFile = DWORD(path.size());
        dialog.lpstrFilter = L"PS2 ISO (*.iso)\0*.iso\0";
        dialog.lpstrTitle = m_bLiberty ? L"Liberty City Stories - US PS2 ISO v1.01 (SLUS-21423)"
                                       : L"Vice City Stories - US PS2 ISO v1.00 (SLUS-21590)";
        dialog.Flags =
            OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT | OFN_EXPLORER;
        m_bWaitRelease = true;
        const auto active = menu[0x5c];
        const auto close = menu[0x32], activate = menu[0x33];
        const auto page = screen;
        const auto item = row;
        m_bBrowsing = true;
        BOOL chosen;
        DWORD error;
        {
            CFileDialogCursor cursor(dialog.hwndOwner);
            chosen = GetOpenFileNameW(&dialog);
            error = chosen ? 0 : CommDlgExtendedError();
        }
        m_bBrowsing = false;
        m_bCursor = true;
        // SA queues another pause page when focus comes back from a modal
        // window. Preserve the already active menu and its selected slot.
        if (active && menu[0x5c])
        {
            LogLine("STORIES chooser page=%u close=%u activate=%u", screen, menu[0x32], menu[0x33]);
            menu[0x32] = close;
            menu[0x33] = activate;
            screen = page;
            row = item;
        }
        if (chosen)
            return path.c_str();
        if (error)
            LogLine("STORIES file dialog error=%lu", error);
        return {};
    }

    void CStoriesMessageScreen::Checking()
    {
        Render("Checking Stories files...", nullptr, 0, -1, false);
    }

    void CStoriesMessageScreen::Draw()
    {
        static const char* const disclaimer[] = {
            "San Andreas Stories Runtime (SASR) is a virtual machine (VM) that",
            "translates mission script opcodes from Liberty City Stories and",
            "Vice City Stories into San Andreas engine commands. Due to",
            "differences in engine implementation, gameplay may not always",
            "accurately reproduce the original games' behaviour.",
            nullptr,
            "SASR and San Andreas Legacy Framework (SALF) are two separate",
            "projects developed by different authors. If you encounter any",
            "issues with SASR, please report them directly to me instead of",
            "contacting the SALF author: (nurupo)."};
        if (m_Message == eStoriesMessage::Disclaimer)
            Render("Disclaimer", disclaimer, int(std::size(disclaimer)), m_nChoice, true);
        else
        {
            const char* lines[] = {m_bLiberty ? "Liberty City Stories" : "Vice City Stories",
                                   m_bLiberty ? "US PS2 ISO v1.01 (SLUS-21423)" : "US PS2 ISO v1.00 (SLUS-21590)",
                                   nullptr, "Select your ISO or place it in",
                                   m_bLiberty ? "update\\gtalcs\\" : "update\\gtavcs\\"};
            Render(m_Message == eStoriesMessage::Missing ? "ISO Not Found" : "Invalid ISO", lines,
                   int(std::size(lines)), m_nChoice, false);
        }
        if (m_bCursor && *reinterpret_cast<void**>(menu + sa::addr::MouseSprite))
        {
            const float size = *reinterpret_cast<int*>(sa::addr::ScreenHeight) * (18.f / 448.f);
            const float rect[] = {float(m_nX), m_nY + size, m_nX + size, float(m_nY)};
            const unsigned white = 0xffffffff;
            reinterpret_cast<void(__thiscall*)(void*, const void*, const unsigned*)>(sa::addr::DrawSpriteRect)(
                menu + sa::addr::MouseSprite, rect, &white);
        }
        if (++m_nFrames == 6 && probe::enabled)
            SnapMenu(611000 + unsigned(m_Message));
    }
} // namespace stories::host::setup
