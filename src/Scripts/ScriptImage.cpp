#include "Scripts/ScriptImage.h"
#include "Game/VCS/ScriptSignatures.h"
namespace stories::scm
{
    void CScriptImage::LoadMission(u32 index) const
    {
        if (m_Segments.empty())
            return; // offline scan uses a full, validated image
        Require(index < m_Segments.size(), "bad mission index");
        if (!m_Segments[index].empty())
            return;
        const u32 begin = m_Offsets[index], size = m_Offsets[index + 1] - begin;
        Require(size > 0 && size <= 38569, "mission size");
        Bytes local(size);
        std::ifstream scm(m_Script, std::ios::binary);
        Require(bool(scm.seekg(8 + begin).read((char*)local.data(), size)), "mission read failed");
        std::string hash = Hash256(local), want;
        for (unsigned i = 0; i < 32; i++)
        {
            unsigned b = m_Digests.at(32 * index + i);
            want += "0123456789abcdef"[b >> 4];
            want += "0123456789abcdef"[b & 15];
        }
        Require(hash == want, "mission hash mismatch");
        m_Segments[index] = std::move(local);
        if (m_OnSegment)
            m_OnSegment(index, begin + 8, size, hash);
    }

    void CScriptImage::Load(const fs::path& cache, bool split)
    {
        m_Segments.clear();
        m_Script = cache / "main.scm";
        constexpr u32 size = 1876562;
        Require(fs::file_size(m_Script) == size, "bad local MAIN.SCM length");
        std::ifstream scm(m_Script, std::ios::binary);
        m_Bytes.resize(split ? 248555 : size);
        Require(bool(scm.read((char*)m_Bytes.data(), m_Bytes.size())), "MAIN.SCM read failed");
        m_Checksum = Hash256(m_Bytes);
        Require(m_Checksum == (split ? "be83da4b72ed19b651098cb4ee562f437c1d089468af33263d9ce3e015e76bc2"
                                     : "3cd356b27e6abedbcc59422840d96d31685f9de6911f9b968e544d5ce1ffdb32"),
                "main.scm integrity mismatch");
        static_assert(sizeof vcs::operandCounts == sizeof m_aArity);
        memcpy(m_aArity.data(), vcs::operandCounts, sizeof m_aArity);
        m_nMainSize = Read<u32>(0);
        m_Bytes.erase(m_Bytes.begin(), m_Bytes.begin() + 8);
        m_nModelTable = Read<u32>(3);
        auto table = Read<u32>(m_nModelTable + 3);
        m_nEntry = Read<u32>(table + 3);
        auto n = Read<u32>(table + 16);
        Require(n == 101 && table + 20 + 4 * n == m_nEntry, "mission table mismatch");
        m_Offsets.clear();
        for (u32 i = 0; i < n; i++)
            m_Offsets.push_back(Read<u32>(table + 20 + 4 * i));
        m_Offsets.push_back(size - 8);
        Require(m_Offsets.front() == m_nMainSize && std::is_sorted(m_Offsets.begin(), m_Offsets.end()),
                "bad offsets");
        if (split)
        {
            m_Digests.resize(n * 32);
            std::ifstream hashes(cache / "script/missions.sha256", std::ios::binary);
            Require(bool(hashes.read((char*)m_Digests.data(), m_Digests.size())) &&
                        Hash256(m_Digests) == "fd350cbc2098cf6620e24e3d9464697d24fcead488c94918605df0ed1c1da8df",
                    "bad mission index");
            m_Segments.resize(n);
        }
    }
} // namespace stories::scm
