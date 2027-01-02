#pragma once
#include "Installer/Installer.h"

namespace stories::install
{
    // Build per-title streaming directories without changing the host IMG files.
    class CHostConverter
    {
        fs::path m_Host;
        fs::path m_Output;
        std::set<std::string> m_Omit;
        std::vector<std::string> m_Active;
        void Index(const std::string& name);
        void ScanDefinitions(const fs::path& file);
        void SpeechLabels(const fs::path& input);
        void Write(const fs::path& path, View data);
        void Defaults(bool liberty);

    public:
        CHostConverter(fs::path host, fs::path output);
        void Vice(const fs::path& input);
        void Liberty(const fs::path& world);
    };
} // namespace stories::install
