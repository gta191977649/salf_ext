#include "Platform/SA/FileDialogCursor.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include <dinput.h>

namespace stories::host
{
    namespace
    {
        // RenderWare psGlobalType through diMouse on SA 1.0 US x86.
        struct tPlatformGlobals
        {
            HWND window;
            HINSTANCE instance;
            BOOL fullScreen;
            float lastMousePos[2];
            DWORD lastRenderTime;
            IDirectInput8A* input;
            IDirectInputDevice8A* mouse;
        };
        static_assert(offsetof(tPlatformGlobals, mouse) == 0x1c);

        IDirectInputDevice8A* GameMouse(HWND owner)
        {
            const auto ps = *reinterpret_cast<tPlatformGlobals* const*>(sa::addr::PlatformGlobals);
            return ps && ps->window == owner ? ps->mouse : nullptr;
        }

        int SetCount(int count, int target)
        {
            while (count != target)
            {
                const int next = ShowCursor(count < target);
                if (next == count)
                    break;
                count = next;
            }
            return count;
        }
    } // namespace

    void CFileDialogCursor::CheckCursor()
    {
        const HWND active = GetActiveWindow();
        if (!active || active == m_Owner || GetAncestor(active, GA_ROOTOWNER) != m_Owner)
            return;

        // The dialog pumps messages after the initial focus change. SA can hide
        // the pointer again. Leave the shell's text and resize cursors alone.
        CURSORINFO info{sizeof(info)};
        if (GetCursorInfo(&info) && (info.flags & CURSOR_SHOWING) && info.hCursor && GetCursor())
            return;
        const int count = ShowCursor(TRUE) - 1;
        SetCount(count + 1, count > 0 ? count : 0);
        if (count < 0 || !GetCursor())
        {
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
            ++m_Recoveries;
        }
    }

    LRESULT CALLBACK CFileDialogCursor::OnOwnerMessage(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR id,
                                                       DWORD_PTR data)
    {
        auto& self = *reinterpret_cast<CFileDialogCursor*>(data);
        if (message == WM_TIMER && w == id)
        {
            self.CheckCursor();
            return 0;
        }
        if (message == WM_SETCURSOR)
        {
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
            return TRUE;
        }
        return DefSubclassProc(window, message, w, l);
    }

    CFileDialogCursor::CFileDialogCursor(HWND owner) : m_Owner(owner)
    {
        if (owner)
        {
            // An acquired exclusive DirectInput mouse can suppress the Windows
            // pointer independently of the thread's ShowCursor count.
            if (auto* mouse = GameMouse(owner); mouse && mouse->Unacquire() == DI_OK)
                m_Mouse = mouse;
            const auto id = reinterpret_cast<UINT_PTR>(this);
            if (SetWindowSubclass(owner, OnOwnerMessage, id, id))
                m_Timer = SetTimer(owner, id, 32, nullptr);
            m_bCaptured = GetCapture() == owner && ReleaseCapture();
            RECT bounds{};
            if (GetForegroundWindow() == owner && GetWindowRect(owner, &bounds) && GetClipCursor(&m_Clip) &&
                m_Clip.left >= bounds.left && m_Clip.top >= bounds.top && m_Clip.right <= bounds.right &&
                m_Clip.bottom <= bounds.bottom)
                m_bClipped = ClipCursor(nullptr);
        }
        m_Previous = SetCursor(LoadCursor(nullptr, IDC_ARROW));
        m_Count = ShowCursor(TRUE) - 1;
        if (m_Count < 0)
            SetCount(m_Count + 1, 0);
    }

    CFileDialogCursor::~CFileDialogCursor()
    {
        if (m_Timer)
            KillTimer(m_Owner, m_Timer);
        if (m_Owner)
            RemoveWindowSubclass(m_Owner, OnOwnerMessage, reinterpret_cast<UINT_PTR>(this));
        const int restored = SetCount(ShowCursor(FALSE), m_Count);
        SetCursor(m_Previous);
        if (m_Owner && GetForegroundWindow() == m_Owner)
        {
            if (m_bClipped)
                ClipCursor(&m_Clip);
            if (m_bCaptured && !GetCapture())
                SetCapture(m_Owner);
            if (m_Mouse && GameMouse(m_Owner) == m_Mouse)
                m_Mouse->Acquire();
        }
        LogLine("STORIES cursor before=%d restored=%d mouseReleased=%d recovered=%u", m_Count, restored,
                m_Mouse != nullptr, m_Recoveries);
    }
} // namespace stories::host
