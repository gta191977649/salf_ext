#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    class CHandlingConverter
    {
        using Row = std::vector<std::string>;
        fs::path m_Root;
        bool m_Liberty;
        View m_Game;
        std::map<unsigned, std::string> Donors() const;
        std::string Watercraft(unsigned id, unsigned type, Row& row) const;
        static std::string Format(double value);

    public:
        CHandlingConverter(const fs::path& root, bool liberty, View game);
        Bytes Convert() const;
    };
} // namespace stories::install
