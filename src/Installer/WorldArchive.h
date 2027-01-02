#pragma once
#include "Installer/ImgArchive.h"

namespace stories::install
{
    class CStoryLights;
    class CWorldArchive
    {
        std::map<std::string, std::string> m_Aliases;
        std::vector<std::pair<std::string, std::string>> m_Weapons;
        void Bind(const fs::path& work, bool liberty);
        void RenameFrame(Bytes& data, const std::string& old, const std::string& name) const;
        void RenameCollisions(Bytes& data) const;
        void World(const fs::path& work, bool liberty, const std::function<void()>& poll) const;
        static void ViceWeapons(const fs::path& root, const fs::path& work, const std::function<void()>& poll);

    public:
        static void Prepare(const fs::path& sourcePath, const fs::path& work,
                            const std::map<std::string, std::string>& aliases, CStoryLights& lights,
                            const std::function<void()>& poll);
        static void Convert(const fs::path& root, const fs::path& work, bool liberty,
                            const std::function<void()>& poll);
    };
} // namespace stories::install
