#pragma once
#include "Installer/ModelGeometry.h"

namespace stories::install
{
    class CCastConverter
    {
        CISOReader& m_Disc;
        fs::path m_Input;
        std::function<void()> m_Poll;
        std::set<std::string> Actors() const;
        void Write(const std::string& name, View data) const;

    public:
        CCastConverter(CISOReader& disc, fs::path input, std::function<void()> poll);
        void Convert();
    };
} // namespace stories::install
