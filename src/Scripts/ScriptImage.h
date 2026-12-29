#pragma once
#include "Core/General.h"
namespace stories::scm
{
    class CScriptImage
    {
    public:
        Bytes m_Bytes;
        std::array<int8_t, 2048> m_aArity{};
        std::vector<u32> m_Offsets;
        u32 m_nMainSize = 0, m_nEntry = 0, m_nModelTable = 0;
        std::string m_Checksum;
        // Keep the disc's original absolute script addresses even though the
        // resident main and every requested mission have separate allocations.
        fs::path m_Script;
        Bytes m_Digests;
        mutable std::vector<Bytes> m_Segments;
        std::function<void(u32, u32, u32, const std::string&)> m_OnSegment;
        void LoadMission(u32 index) const;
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
        void Load(const fs::path& cache, bool split = false);
    };

} // namespace stories::scm
