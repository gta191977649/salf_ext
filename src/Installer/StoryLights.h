#pragma once
#include "Installer/IsoReader.h"
namespace stories::install
{
    class CStoryLights
    {
        std::map<std::string, Bytes> m_Effects;

    public:
        void Collect(const fs::path& root, View game);
        void Attach(const std::string& name, Bytes& model);
        void Verify() const;
    };
} // namespace stories::install
