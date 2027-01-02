#pragma once
#include "Installer/Installer.h"
namespace stories::install
{
    class CLcsHudConverter
    {
        CISOReader& m_Disc;
        std::function<void()> m_Poll;
        std::vector<std::pair<std::string, u32>> Images(const std::string& dictionary) const;

    public:
        using Inventory = std::map<std::string, std::map<fs::path, std::string>>;
        Inventory Convert(CGameInstaller& task) const;
        CLcsHudConverter(CISOReader& disc, std::function<void()> poll);
        Bytes Particles() const;
        std::pair<Bytes, Bytes> Icons() const;
        std::pair<Bytes, Bytes> Radar() const;
    };
} // namespace stories::install
