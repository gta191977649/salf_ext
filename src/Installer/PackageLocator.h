#pragma once
#include "Core/ResourceManifest.h"
namespace stories::install
{
    class CPackageLocator
    {
    public:
        static fs::path Find(const fs::path& host, eStory game, bool installedOnly = false);
        static fs::path Disc(const fs::path& root, eStory game);
        static void Stage(const fs::path& root, const fs::path& work, eStory game,
                          const std::function<void()>& poll);
        static void Publish(const fs::path& root, eStory game, const std::function<void()>& poll,
                            bool consent = false, bool verifyOnly = false);
    };
} // namespace stories::install
