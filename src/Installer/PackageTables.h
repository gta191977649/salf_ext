#pragma once
#include "Installer/Installer.h"
namespace stories::install
{
    class CPackageTables
    {
        static Bytes Radio(const fs::path& audio, bool liberty);
        static std::string Route(View game, u32 route, u32 intervals);
        static Bytes Transit(View game);

    public:
        static std::string Decimal(double value);
        static Bytes Ferry(View game);
        static std::string Real(View data, u32 pos);
        static void Convert(const fs::path& root, const fs::path& work, CISOReader& disc, bool liberty);
    };
} // namespace stories::install
