#pragma once
#include "Renderer/UserDisplay.h"
#include "Audio/Audio.h"

namespace vcs
{
    class CWorld;
    class CHud
    {
    public:
        CHud() = default;
        CHud(const CHud&) = delete;
        CHud& operator=(const CHud&) = delete;
        ~CHud();
        void Process(unsigned dt, bool hidden);
        void DrawPager();
        void DrawScriptText(CWorld& world);

        CPager m_Pager;

    private:
        CAudioVoice m_PagerTone;
        bool m_bLoaded = false;
        void* m_pHud = nullptr;
        void* m_pFonts = nullptr;
        void* m_pPager = nullptr;
        void* m_pLetters = nullptr;
        void LoadPager();
    };
} // namespace vcs
