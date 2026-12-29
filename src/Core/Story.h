#pragma once
#include "Core/General.h"

namespace stories
{
    enum class eStory
    {
        VCS,
        LCS
    };

    enum class eStoryBuild : u8
    {
        Retail,
        E3
    };

    struct tStoryProfile
    {
        eStory story;
        const char* release;
        const char* script;
        u32 size, resident, largest, count;
        const char* digest;
        const char* residentDigest;
        const char* indexDigest;
        eStoryBuild build = eStoryBuild::Retail;
        bool germanGame = false;
    };

    const tStoryProfile& GetStoryProfile(eStory story);
    namespace vcs
    {
        extern const tStoryProfile Profile;
    }
    namespace lcs
    {
        extern const tStoryProfile Profile;
    }
} // namespace stories
