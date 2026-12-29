#include "Core/Story.h"

namespace stories
{
    const tStoryProfile& GetStoryProfile(eStory story)
    {
        switch (story)
        {
        case eStory::VCS:
            return vcs::Profile;
        case eStory::LCS:
            return lcs::Profile;
        }
        throw std::invalid_argument("Invalid Stories release");
    }
} // namespace stories
