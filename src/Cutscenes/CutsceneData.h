#pragma once
#include "Core/General.h"
#include <locale>
#include "Core/Vector.h"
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
        struct tKeyFrame
        {
            std::array<float, 4> rotation;
            CVector position;
            float seconds;
        };
        struct tTrack
        {
            std::string name;
            int tag = -1;
            bool translated = false;
            bool ordered = true;
            std::vector<tKeyFrame> keys;
            tKeyFrame Sample(float seconds) const;
            CVector LocalPosition(const tKeyFrame& key, CVector reset, bool skinned, bool extract) const;
        };
        using tTracks = std::vector<tTrack>;
        static bool MatchesRigidChild(const tTracks& tracks, const std::string& child);
        static bool MatchesRigidClump(const tTracks& tracks, const std::string& child);
        std::map<std::string, tTracks> m_Clips;
        struct tCastEntry
        {
            std::string name, clip;
        };
        std::vector<tCastEntry> m_Cast;
        std::array<double, 3> m_aOrigin{};
        static std::string Member(const fs::path& anim, const std::string& name);
        void ReadClips(const std::string& bytes, bool tracks = false);
        void ReadCut(std::string text);
        void ReadCamera(std::string text);
        CCutsceneData(const fs::path& anim, const std::string& key, bool tracks = false);
    };
} // namespace stories
