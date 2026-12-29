#pragma once
#include "Platform/SA/Clump.h"
namespace stories
{
    class CModelInfo;
    class CFerry
    {
    public:
        void EnableFerryPath(int path, const fs::path& root, CModelInfo& models);
        void Process(unsigned dt);
        void Render() const;

    private:
        struct tNode
        {
            CVector position;
            float distance;
        };
        struct tInterval
        {
            float time, distance, speed, acceleration;
        };
        std::vector<tNode> m_Nodes;
        std::vector<tInterval> m_Intervals;
        std::array<sa::CClump, 2> m_Boats;
        float m_fDuration = 0;
        unsigned m_nClock = 0;
    };
} // namespace stories
