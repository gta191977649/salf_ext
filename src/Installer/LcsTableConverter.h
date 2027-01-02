#pragma once
#include "Installer/Installer.h"

namespace stories::install
{
    class CLcsTableConverter
    {
        CISOReader& m_Disc;
        CGameInstaller& m_Installer;
        View m_Game;
        std::map<std::string, std::string> m_Rows;

        void Write(const std::string& name, const Bytes& data);
        void Zones();
        void Paths();
        void Climate();
        void Weapons();
        void Vehicles();

    public:
        CLcsTableConverter(CISOReader& disc, CGameInstaller& installer);
        std::string Convert();
    };
} // namespace stories::install
