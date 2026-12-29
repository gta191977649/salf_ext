#pragma once
#include "Core/General.h"
#include <locale>
namespace stories
{
    class CCutsceneData
    {
    public:
        struct Caption
        {
            unsigned start, stop;
            std::string key;
        };
        using Key = std::array<double, 10>;
        using Frame = std::array<float, 8>;
        std::vector<Caption> m_Captions;
        std::vector<Frame> m_Frames;
        std::vector<bool> m_ShotStarts;
        std::set<std::string> m_Clips;
        std::array<double, 3> m_aOrigin{};
        static std::string Member(const fs::path& anim, const std::string& name);
        void ReadClips(const std::string& bytes);
        void ReadCut(std::string text);
        void ReadCamera(std::string text);
        CCutsceneData(const fs::path& anim, const std::string& key);
    };
} // namespace stories
