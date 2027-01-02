#pragma once
#include "Installer/ImgArchive.h"

namespace stories::install
{
    class CStoryArchive
    {
        std::ofstream m_Stream;
        Bytes m_Index;
        std::set<std::string> m_Names;

    public:
        CStoryArchive(const fs::path& path, u32 count);
        void Add(const std::string& name, View data);
        void Close();
        static std::vector<std::string> Names(View index);
    };
} // namespace stories::install
