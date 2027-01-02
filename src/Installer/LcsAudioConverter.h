#pragma once
#include "Installer/Installer.h"

namespace stories::install
{
    class CLcsAudioConverter
    {
        CISOReader& m_Disc;
        CGameInstaller& m_Installer;
        std::map<std::string, std::string> m_Inventory;

        void Record(const std::string& name, u32 size, const std::string& digest);
        void Write(const std::string& name, const Bytes& bytes);
        void Copy(const std::string& name, tDiscExtent extent);
        void Streams();
        void Banks();

    public:
        CLcsAudioConverter(CISOReader& disc, CGameInstaller& installer);
        std::string Convert();
    };
} // namespace stories::install
