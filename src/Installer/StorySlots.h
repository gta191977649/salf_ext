#pragma once
#include "Installer/StoryPackage.h"

namespace stories::install
{
    class CStorySlots
    {
        using Rows = package::Rows;
        fs::path m_Root, m_Work, m_Host;
        Rows& m_Lines;
        std::string m_Prefix;
        std::set<int> m_Stock;
        std::set<std::string> m_Reserved;
        std::string Local(std::string path) const;
        fs::path Source(const std::string& path) const;
        std::string& Find(const std::string& start, const std::string& end = "");
        std::string Role(const std::string& role);
        void Set(const std::string& role, const std::string& path);
        void Image(const std::string& stem, const std::string& path);
        void Index(const std::string& stem, const std::string& role, const std::string& dest,
                   const package::Aliases* vehicles = nullptr);
        void Weapons(Rows& bindings, const std::set<std::string>& occupied);
        void ViceRoster();
        void Profiles();

    public:
        CStorySlots(const fs::path& root, const fs::path& work, Rows& lines, std::string prefix);
        void Maps(bool liberty);
        void Liberty(Rows defaults);
        void Vice(const std::function<void()>& poll);
        void Stock(bool liberty);
        void Doors(View game);
    };
} // namespace stories::install
