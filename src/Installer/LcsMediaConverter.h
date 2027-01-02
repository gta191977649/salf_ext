#pragma once
#include "Installer/Installer.h"

namespace stories::install
{
    class CLcsMediaConverter
    {
        CISOReader& m_Disc;
        fs::path m_Work;
        std::function<void()> m_Poll;

        void Write(const fs::path& relative, View data);
        void Texture(const fs::path& name, Bytes data);

    public:
        CLcsMediaConverter(CISOReader& disc, fs::path root, std::function<void()> poll);
        void Textures();
        void Wheels();
    };
} // namespace stories::install
