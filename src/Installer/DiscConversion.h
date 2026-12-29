#pragma once
#include "Installer/Installer.h"

namespace stories::install
{
    inline constexpr char RuntimeIndex[] = ".install/runtime.lst";
    inline constexpr char RuntimeRevision[] = "VCS-SLUS21590-runtime-4";

    bool AddRuntimeFiles(const fs::path& root, std::vector<std::string>& files);
    void RunDiscWorker(const fs::path& tool, const fs::path& work, const std::wstring& arguments,
                       const std::function<void()>& poll);

    class CDiscConversion
    {
        CGameInstaller& m_Installer;
        fs::path m_Work;

        void PrepareInputs();
        void RunWorker();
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
