#include "Scripts/ScriptImage.h"
namespace stories::scm
{
    tScriptLayout ReadLayout(std::span<const u8> file, const tStoryProfile& profile)
    {
        Require(file.size() == profile.size || file.size() == profile.resident + 8, "bad script length");
        auto word = [&](size_t at)
        {
            Require(at <= file.size() && file.size() - at >= 4, "truncated SCM table");
            u32 value;
            std::memcpy(&value, file.data() + at, sizeof value);
            return value;
        };
        Require(word(0) == profile.resident && word(4) == profile.largest, "wrong script sizes");
        auto jump = [&](u32 pc)
        {
            Require(pc <= profile.resident - 7 && (word(8 + pc) & 0xffffff) == 0x060002, "bad header jump");
            auto dest = word(11 + pc);
            Require(dest >= pc + 7 && dest < profile.resident, "header target out of bounds");
            return dest;
        };
        tScriptLayout layout{};
        layout.modelTable = jump(0);
        auto table = jump(layout.modelTable);
        layout.missionTable = table;
        // Both Stories formats store 24-byte names following the variable indices.
        // Entry zero is reserved. Negative script operands index the remaining names.
        const auto list = layout.modelTable + 12ULL + 2ULL * word(8 + layout.modelTable + 8);
        Require(list + 4 <= table, "invalid script model list offset");
        const auto count = word(8 + size_t(list));
        Require(count && list + 4 + 24ULL * count == table, "invalid script model list length");
        layout.modelNames.reserve(count);
        for (u32 i = 0; i < count; ++i)
        {
            const auto name = reinterpret_cast<const char*>(file.data() + 8 + size_t(list) + 4 + i * 24);
            const auto end = std::find(name, name + 24, '\0');
            Require(end != name + 24, "unterminated script model name");
            layout.modelNames.emplace_back(name, end);
        }
        layout.entry = jump(table);
        Require(word(8 + table + 12) == profile.largest && word(8 + table + 16) == profile.count &&
                    table + 20 + 4 * profile.count == layout.entry,
                "mission table mismatch");
        for (u32 i = 0; i < profile.count; ++i)
            layout.offsets.push_back(word(8 + table + 20 + 4 * i));
        layout.offsets.push_back(profile.size - 8);
        Require(layout.offsets.front() == profile.resident, "invalid resident boundary");
        for (u32 i = 0; i < profile.count; ++i)
            Require(layout.offsets[i] < layout.offsets[i + 1] &&
                        layout.offsets[i + 1] - layout.offsets[i] <= profile.largest,
                    "invalid segment range");
        return layout;
    }

    const std::string& CScriptImage::GetModelName(int scriptModelId) const
    {
        const u32 index = 0u - u32(scriptModelId);
        Require(scriptModelId < 0 && index < m_ModelNames.size(), "invalid script model reference");
        return m_ModelNames[index];
    }

    void CScriptImage::LoadMission(u32 index) const
    {
        if (m_Segments.empty())
            return; // offline scan uses a full, validated image
        Require(index < m_Segments.size(), "bad mission index");
        if (!m_Segments[index].empty())
            return;
        const u32 begin = m_Offsets[index], size = m_Offsets[index + 1] - begin;
        Require(size > 0 && size <= Profile().largest, "mission size");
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

    void CScriptImage::Load(const fs::path& cache, bool split, eStory story)
    {
        LoadFiles(cache / "main.scm", cache / "script/missions.sha256", split, story);
    }

    void CScriptImage::LoadFiles(fs::path path, const fs::path& indexPath, bool split, eStory story)
    {
        const auto& profile = GetStoryProfile(story);
        Require(fs::file_size(path) == profile.size, "bad local MAIN.SCM length");
        std::ifstream stream(path, std::ios::binary);
        Bytes bytes(split ? profile.resident + 8 : profile.size);
        Require(bool(stream.read((char*)bytes.data(), bytes.size())), "MAIN.SCM read failed");
        auto digest = Hash256(bytes);
        Require(digest == (split ? profile.residentDigest : profile.digest), "main.scm integrity mismatch");
        auto layout = ReadLayout(bytes, profile);
        Bytes index;
        if (split)
        {
            index.resize(profile.count * 32);
            std::ifstream hashes(indexPath, std::ios::binary);
            Require(bool(hashes.read((char*)index.data(), index.size())) && hashes.peek() == EOF &&
                        Hash256(index) == profile.indexDigest,
                    "bad mission index");
        }
        m_pProfile = &profile;
        m_pFormat = &GetScriptFormat(story);
        for (size_t i = 0; i < m_aArity.size(); ++i)
            m_aArity[i] = Lookup(i).operation == eOperation::Unknown ? -2 : Lookup(i).arity;
        m_Script = std::move(path);
        m_Checksum = std::move(digest);
        bytes.erase(bytes.begin(), bytes.begin() + 8);
        m_Bytes = std::move(bytes);
        m_nMainSize = profile.resident;
        m_nModelTable = layout.modelTable;
        m_nMissionTable = layout.missionTable;
        m_ModelNames = std::move(layout.modelNames);
        m_nEntry = layout.entry;
        m_Offsets = std::move(layout.offsets);
        m_Digests = std::move(index);
        m_Segments.assign(split ? profile.count : 0, {});
    }
} // namespace stories::scm
