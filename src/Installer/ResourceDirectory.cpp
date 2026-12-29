#include "Installer/ResourceDirectory.h"
#include "Installer/Installer.h"

namespace stories::install
{
    static constexpr u32 SectorSize = 2048;
    static constexpr const char* Kinds[] = {"mdl", "xtx", "col2", "anim", "extra"};
    static constexpr u32 Signatures[] = {0x6d646c, 0x746578, 0x636f6c32, 0x616e696d, 0x6d646c};

    CResourceDirectory::CResourceDirectory(CISOReader& disc) : m_Disc(disc), m_Image(disc.Find("GTA3PS2.IMG"))
    {
        // g3DTZ CStreaming (VCS + PS2): 24-byte streaming records and a separate CDirectory.
        const auto game = disc.GameData();
        const auto stream = Word(game, 0x7c);
        Require(stream && stream <= game.size() - 0xf0 && m_Image.size % SectorSize == 0,
                "invalid streaming data");
        const u32 limits[] = {0, Word(game, stream + 8), Word(game, stream + 12), Word(game, stream + 16),
                              Word(game, stream + 20)};
        const auto table = Word(game, stream + 0xc8);
        Require(std::is_sorted(std::begin(limits), std::end(limits)) && table && table <= game.size() &&
                    limits[4] <= (game.size() - table) / 24,
                "invalid PS2 streaming offsets");
        for (unsigned k = 0; k < 4; ++k)
            for (u32 slot = limits[k]; slot < limits[k + 1]; ++slot)
            {
                const auto row = table + 24 * slot;
                if (const auto size = Word(game, row + 20))
                    m_Entries.push_back({eResourceType(k), slot - limits[k], Word(game, row + 16), size, {}});
            }
        const auto extra = Word(game, stream + 0xe4), count = Word(game, stream + 0xec);
        Require(extra && extra <= game.size() && count <= Word(game, stream + 0xe8) &&
                    count <= (game.size() - extra) / 32,
                "invalid PS2 extra directory");
        for (u32 i = 0; i < count; ++i)
        {
            auto row = extra + i * 32;
            auto name = NameAt(game, row + 8, 24);
            Require(!name.empty() && name.find_first_of("\t\r\n") == std::string::npos, "bad extra model name");
            m_Entries.push_back({eResourceType::Extra, i, Word(game, row), Word(game, row + 4), name});
        }
        std::sort(m_Entries.begin(), m_Entries.end(),
                  [](const auto& a, const auto& b) { return a.sector < b.sector; });
        u32 end = 0;
        for (const auto& e : m_Entries)
        {
            Require(e.sector >= end && e.sectors && Size(e.sector) + e.sectors <= m_Image.size / SectorSize,
                    "overlapping or out-of-bounds GTA3PS2.IMG entry at sector " + std::to_string(e.sector));
            end = e.sector + e.sectors;
        }
    }

    const std::vector<tResourceEntry>& CResourceDirectory::Entries() const
    {
        return m_Entries;
    }

    Bytes CResourceDirectory::Read(const tResourceEntry& e) const
    {
        Require(Size(e.sector) + e.sectors <= m_Image.size / SectorSize &&
                    unsigned(e.type) < std::size(Signatures),
                "invalid streaming extent");
        auto bytes = m_Disc.Read({m_Image.at + Size(e.sector) * SectorSize, e.sectors * SectorSize});
        const auto length = Word(bytes, 8), dataEnd = Word(bytes, 12), reloc = Word(bytes, 16),
                   count = Word(bytes, 20);
        Require(Word(bytes, 0) == Signatures[unsigned(e.type)] && length <= bytes.size() && dataEnd >= 32 &&
                    dataEnd <= length && reloc <= length && count <= (length - reloc) / 4,
                "bad GTA3PS2.IMG resource at sector " + std::to_string(e.sector));
        return bytes;
    }

    Bytes CResourceDirectory::Verify(const std::function<void()>& poll) const
    {
        std::ostringstream out;
        out << "type\tid\tsector\tsectors\tbytes\tsha256\tname\n";
        CDigest digest;
        u32 cursor = 0;
        auto gap = [&](u32 to)
        {
            if (cursor == to)
                return;
            // The US image contains data outside the stream table. Preserve its extent without inventing an ID.
            auto bytes = m_Disc.Read({m_Image.at + Size(cursor) * SectorSize, (to - cursor) * SectorSize});
            digest.Add(bytes.data(), bytes.size());
            out << "unindexed\t-\t" << cursor << '\t' << to - cursor << '\t' << bytes.size() << '\t'
                << Hash256(bytes) << "\t-\n";
        };
        for (const auto& e : m_Entries)
        {
            poll();
            gap(e.sector);
            auto bytes = Read(e);
            digest.Add(bytes.data(), bytes.size());
            out << Kinds[unsigned(e.type)] << '\t' << e.id << '\t' << e.sector << '\t' << e.sectors << '\t'
                << Word(bytes, 8) << '\t' << Hash256(bytes) << '\t' << (e.name.empty() ? "-" : e.name) << '\n';
            cursor = e.sector + e.sectors;
        }
        gap(m_Image.size / SectorSize);
        Require(digest.Finish() == "a4de99ed3e96c4751b5573ab1d5b9680fba587b52b918bd98f993105dd9eb39e",
                "GTA3PS2.IMG does not match SLUS-21590");
        return AsBytes(out.str());
    }
} // namespace stories::install
