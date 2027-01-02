#pragma once
#include <windows.h>

struct IDirectInputDevice8A;

namespace stories::host
{
    class CFileDialogCursor
    {
        HWND m_Owner;
        IDirectInputDevice8A* m_Mouse = nullptr;
        HCURSOR m_Previous;
        int m_Count;
        RECT m_Clip{};
        UINT_PTR m_Timer = 0;
        bool m_bClipped = false;
        bool m_bCaptured = false;
        unsigned m_Recoveries = 0;

        void CheckCursor();
        static LRESULT CALLBACK OnOwnerMessage(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR id,
                                               DWORD_PTR data);

    public:
        explicit CFileDialogCursor(HWND owner);
        ~CFileDialogCursor();
        CFileDialogCursor(const CFileDialogCursor&) = delete;
        CFileDialogCursor& operator=(const CFileDialogCursor&) = delete;
    };
} // namespace stories::host
