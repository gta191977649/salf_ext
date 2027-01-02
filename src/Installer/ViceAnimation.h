#pragma once
#include "Installer/AnpBank.h"

namespace stories::install
{
    class CViceAnimation
    {
        struct tAssociation
        {
            u32 group, action;
            std::string name, block, clip;
        };
        Bytes m_Host;
        std::vector<tAssociation> m_Catalog;

    public:
        std::map<u32, std::pair<std::string, std::string>> m_Styles;
        tRotation m_Neutral;
        CViceAnimation(View game, const fs::path& host);
        Bytes Convert(CISOReader& disc, const std::set<u32>& groups, const fs::path& out,
                      const std::function<void()>& poll) const;
    };
} // namespace stories::install
