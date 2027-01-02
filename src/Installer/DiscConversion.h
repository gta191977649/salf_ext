#pragma once
#include "Installer/Installer.h"

namespace stories::install
{
    inline constexpr char RuntimeIndex[] = ".install/runtime.lst";
    inline constexpr char RuntimeRevision[] = "VCS-SLUS21590-runtime-5";

    bool NeedsFaceUpgrade(const fs::path& root);
    bool AddRuntimeFiles(const fs::path& root, std::vector<std::string>& files);
    class CDiscConversion
    {
        CGameInstaller& m_Installer;
        fs::path m_Work;

        void PrepareInputs();
        void Import(const fs::path& file, const std::string& name);

    public:
        explicit CDiscConversion(CGameInstaller& installer);
        CDiscConversion(const CDiscConversion&) = delete;
        CDiscConversion& operator=(const CDiscConversion&) = delete;
        ~CDiscConversion();

        fs::path RawModels() const;
        void Convert();
    };
} // namespace stories::install
