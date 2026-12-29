#pragma once
#include "Installer/IsoReader.h"
#include <atomic>
#include <chrono>
#include <iostream>
namespace stories::install
{
    inline constexpr char revision[] = "VCS-SLUS21590-core-15";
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
    inline constexpr char ReceiptPath[] = ".install/core.sha256";
    struct tInstallStamp
    {
        LONGLONG published = 0;
        bool Read(const fs::path& receipt);
        bool Matches(const fs::path& file, Size expected) const;
    };
    bool VerifiedInstallUnchanged(const fs::path& root);
    bool Ready(const fs::path& root, const std::function<bool()>& cancel = {});

    // Each profile has a private staging area. A previously validated output is
    // reusable only if its digest matches this converter's expected result.
    class CGameInstaller
    {
    public:
        fs::path m_Root, m_Work, m_SourcePath, m_Host;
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
        std::map<std::string, std::string> m_Expected;
        Size m_Done = 0, m_Total = 0;
        Size m_Reserve = 3ULL * 1024 * 1024 * 1024;
        unsigned m_nReused = 0, m_nWritten = 0, m_nVerifiedMembers = 0;
        bool m_bConsent = false;
        bool m_bRebuild = false;
        CGameInstaller(fs::path base, Progress callback = {}, std::function<bool()> cancel = {});
        void Report(const std::string& name, Size extra = 0);
        CISOReader& Source();
        bool IsValid(const fs::path& p, Size size, const std::string& expected);
        fs::path Stage(const std::string& name, u32 size, const std::string& expected,
                       const std::function<void(Size, u8*, u32)>& fill);
        fs::path Put(const std::string& file, const Bytes& data);
        fs::path Extract(const std::string& file, const std::string& member, u32 size, const char* hash);
        void Publish(const std::function<void()>& verifyPackage = {});
        void Install();
    };
} // namespace stories::install
