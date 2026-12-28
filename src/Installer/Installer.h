#pragma once
#include "Installer/IsoReader.h"
#include <atomic>
#include <chrono>
#include <iostream>
namespace vcs::install
{
    inline constexpr char revision[] = "VCS-SLUS21590-core-13";
    using Progress = std::function<void(const std::string&, Size, Size)>;
    struct Cancelled : std::runtime_error
    {
        Cancelled();
    };
    class CDigest
    {
    public:
        BCRYPT_ALG_HANDLE m_Provider = nullptr;
        BCRYPT_HASH_HANDLE m_Handle = nullptr;
        CDigest();
        CDigest(const CDigest&) = delete;
        ~CDigest();
        void Add(const u8* p, u32 n);
        std::string Finish();
    };
    void Safe(const fs::path& path);
    void Directories(const fs::path& base, const fs::path& relative);
    Bytes SmallFile(const fs::path& p);
    std::string TableText();
    std::string AudioName(const tStreamInfo& s);
    std::vector<std::string> Required();
    std::string Receipt(const fs::path& root);
    bool Ready(const fs::path& root);

    // Each profile has a private staging area. A previously validated output is
    // reusable only if its digest matches this converter's expected result.
    class CGameInstaller
    {
    public:
        fs::path m_Root, m_Work, m_SourcePath;
        Progress m_Progress;
        std::function<bool()> m_Cancelled;
        std::unique_ptr<CISOReader> m_Disc;
        std::function<void(Bytes)> m_Background;
        Bytes m_Buffer = Bytes(512 * 1024);
        struct Part
        {
            std::string name, hash;
            bool replace;
        };
        std::vector<Part> m_Pending;
        Size m_Done = 0, m_Total = 0;
        unsigned m_nReused = 0, m_nWritten = 0;
        bool m_bConsent = false;
        CGameInstaller(fs::path base, Progress callback = {}, std::function<bool()> cancel = {});
        void Report(const std::string& name, Size extra = 0);
        CISOReader& Source();
        bool IsValid(const fs::path& p, Size size, const std::string& expected);
        fs::path Stage(const std::string& name, u32 size, const std::string& expected,
                       const std::function<void(Size, u8*, u32)>& fill);
        fs::path Put(const std::string& file, const Bytes& data);
        fs::path Extract(const std::string& file, const std::string& member, u32 size, const char* hash);
        void Publish();
        void Install();
    };
} // namespace vcs::install
