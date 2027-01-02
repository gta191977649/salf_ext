#pragma once
#include "Core/General.h"
#include "Installer/UsDisc.h"
#include <string_view>
#include <span>
#include <windows.h>
#include <bcrypt.h>
namespace stories
{
    enum class eStory;
}
namespace stories::install
{
    using Size = uint64_t;
    using View = std::span<const u8>;
    u32 Word(View src, size_t at);
    std::string NameAt(View src, size_t at, size_t n);
    struct tDiscExtent
    {
        Size at;
        u32 size;
    };
    class CISOReader
    {
        std::ifstream m_File;
        Size m_Length;
        eStory m_Story;
        tDiscExtent m_Root{};
        Bytes m_GameData;
        std::vector<std::string> m_SoundBanks;
        static tDiscExtent ReadExtent(View dir, size_t pos);
        tDiscExtent Locate(const std::string& path, bool directory);

    public:
        explicit CISOReader(const fs::path& path);
        CISOReader(const fs::path& path, eStory story);
        void VerifyImage(std::string_view hash, const std::function<void()>& poll);
        View GameData();
        const std::vector<std::string>& SoundBanks();
        const std::string& SoundBank(unsigned bank);
        void Fetch(Size offset, u8* data, u32 bytes);
        Bytes Read(tDiscExtent ext);
        tDiscExtent Find(const std::string& path);
        std::vector<std::pair<std::string, tDiscExtent>> Members(const std::string& folder);
    };
    Bytes RawDigest(View data);
    Bytes MissionDigests(View src, eStory story);
    using Text = std::map<std::string, std::string>;
    Text GxtTable(View src, const std::string& table);
    std::string StationNames(const Text& main);
    void TranslateSubtitle(std::string& text);
    std::string ScriptText(Text main, const Text& extra, std::map<std::string, int>* lengths = nullptr);
    Bytes AsBytes(const std::string& s);

} // namespace stories::install
