#pragma once
#include "Scripts/ScriptFormat.h"
#include <span>
namespace stories::scm
{
    struct tScriptLayout
    {
        u32 modelTable, missionTable, entry;
        std::vector<u32> offsets;
        std::vector<std::string> modelNames;
    };
    tScriptLayout ReadLayout(std::span<const u8> file, const tStoryProfile& profile);

    class CScriptImage
    {
    public:
        const tStoryProfile& Profile() const
        {
            return *m_pProfile;
        }
        const tCommandSpec& Lookup(u32 id) const
        {
            return m_pFormat->commands.at(id);
        }
        Bytes m_Bytes;
        std::array<int8_t, 2048> m_aArity{};
        std::vector<u32> m_Offsets;
        u32 m_nMainSize = 0, m_nEntry = 0, m_nModelTable = 0, m_nMissionTable = 0;
        std::string m_Checksum;
        // Keep the disc's original absolute script addresses even though the
        // resident main and every requested mission have separate allocations.
        fs::path m_Script;
        Bytes m_Digests;
        mutable std::vector<Bytes> m_Segments;
        std::function<void(u32, u32, u32, const std::string&)> m_OnSegment;
        void LoadMission(u32 index) const;
        size_t GetModelCount() const
        {
            return m_ModelNames.size();
        }
        const std::string& GetModelName(int scriptModelId) const;
        template <class T> T Read(u32 p) const
        {
            const Bytes* buffer = &m_Bytes;
            if (!m_Segments.empty() && p >= m_nMainSize)
            {
                Require(p < m_Offsets.back(), "mission address out of range");
                size_t id = std::upper_bound(m_Offsets.begin(), m_Offsets.end(), p) - m_Offsets.begin() - 1;
                buffer = &m_Segments.at(id);
                p -= m_Offsets[id];
            }
            Require(p <= buffer->size() && sizeof(T) <= buffer->size() - p,
                    "SCM read out of range or mission not loaded");
            T v;
            std::memcpy(&v, buffer->data() + p, sizeof v);
            return v;
        }
        void LoadFiles(fs::path path, const fs::path& indexPath, bool split, eStory story);
        void Load(const fs::path& cache, bool split = false, eStory story = eStory::VCS);

    private:
        std::vector<std::string> m_ModelNames;
        const tStoryProfile* m_pProfile = &GetStoryProfile(eStory::VCS);
        const tScriptFormat* m_pFormat = &GetScriptFormat(eStory::VCS);
    };

} // namespace stories::scm
