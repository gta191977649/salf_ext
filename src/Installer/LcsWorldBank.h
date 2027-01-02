#pragma once
#include "Installer/Installer.h"

namespace stories::install
{
    class CLcsWorldBank
    {
        CISOReader& m_Disc;
        View m_Game;
        fs::path m_Output;
        void Write(const fs::path& name, View data) const;
        void PedestrianGroups() const;
        void Entities() const;
        void Streamed() const;
        void Resident() const;

    public:
        CLcsWorldBank(CISOReader& disc, const fs::path& output);
        void Convert() const;
    };
} // namespace stories::install
