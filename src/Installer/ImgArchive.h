#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    // VER2 keeps its directory at the start of the image. Only the directory
    // is held while reading production archives in the 32-bit host.
    class CImgArchive
    {
        std::ifstream m_File;
        Bytes m_Directory;
        std::map<std::string, tDiscExtent> m_Entries;

    public:
        explicit CImgArchive(const fs::path& file);
        const Bytes& Directory() const;
        Bytes ReadMember(const std::string& name);
        Bytes ReadModel(const std::string& name);
        static Bytes Pack(std::span<const std::pair<std::string, View>> models);
        static Bytes Pack(const std::map<std::string, Bytes>& models);
    };
} // namespace stories::install
