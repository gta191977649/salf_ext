#pragma once
#include "Core/Vector.h"

namespace stories
{
    class CRubbish
    {
        struct tSheet
        {
            CVector position;
            float angle = 0;
            unsigned remaining = 0;
        };
        void* m_pDictionary = nullptr;
        std::array<void*, 4> m_Rasters{};
        std::array<tSheet, 8> m_Sheets{};
        u32 m_nSeed = 1;
        float Random();
        bool LoadTextures(bool lcs);

    public:
        bool m_bVisible = false;
        ~CRubbish();
        bool SetVisibility(bool show, bool lcs = false);
        void Process(CVector center, unsigned dt);
    };
} // namespace stories
