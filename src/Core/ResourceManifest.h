#pragma once
#include "Core/Story.h"
namespace stories
{
    struct tResourcePath
    {
        std::string engine, absolute;
    };

    struct tArchive
    {
        tResourcePath path;
        std::string role;
        size_t operand, line;
        bool owned;
    };

    class CResourceManifest
    {
    public:
        static CResourceManifest Load(const fs::path& root, eStory game);
        const tResourcePath* Find(const std::string& role) const;
        const tResourcePath& Get(const std::string& role) const;
        void Overlay(const std::map<size_t, fs::path>& replacements, const fs::path& output,
                     const std::map<size_t, fs::path>& placements = {});
        eStory m_Story{};
        fs::path m_Root;
        std::vector<tArchive> m_Archives;
        std::string m_Signature;
        std::vector<fs::path> m_Definitions;
        std::map<size_t, tResourcePath> m_Placements;
        unsigned m_nPlacements = 0;

    private:
        std::map<std::string, tResourcePath> m_Paths;
        std::string m_List;
        tResourcePath Resolve(const std::string& path, bool directory = false) const;
        void Parse(const std::string& text, bool defaults);
    };
} // namespace stories
