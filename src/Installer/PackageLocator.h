#pragma once
#include "Core/ResourceManifest.h"
namespace stories::install
{
    enum class eDiscStatus
    {
        Valid,
        Missing,
        Invalid
    };
    class CPackageLocator
    {
    public:
        static fs::path Find(const fs::path& host, eStory game, bool installedOnly = false,
                             bool allowMissing = false);
        static fs::path Disc(const fs::path& root, eStory game, bool* found = nullptr);
        static eDiscStatus CheckDisc(const fs::path& host, eStory game, fs::path& root, fs::path& source,
                                     const std::function<bool()>& cancel);
        static bool Published(const fs::path& root, eStory game, const std::function<bool()>& cancel);
        static void Stage(const fs::path& root, const fs::path& work, eStory game,
                          const std::function<void()>& poll, const fs::path& sourcePath = {});
        static void Publish(const fs::path& root, eStory game, const std::function<void()>& poll,
                            bool consent = false, bool verifyOnly = false, const fs::path& sourcePath = {});
    };
} // namespace stories::install
