#pragma once
#include "Scripts/Script.h"
namespace vcs
{
    class CModelInfo
    {
    public:
        std::map<int, int> m_Models;
        std::map<u32, int> m_Keys;
        std::map<std::pair<int, int>, std::array<u32, 4>> m_Colours, m_CarColours;
        std::map<u32*, u32> m_CustomColours;
        ~CModelInfo();
        int CarColour(u32 rgb);
        int FindModel(const std::string& name) const;
        int m_nSaveModel = 0;
        void Initialise(CTheScripts& r);
        int GetModelId(int vcs) const;
    };
} // namespace vcs
