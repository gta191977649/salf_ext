#include "Installer/ResourceDirectory.h"
#include "Core/Story.h"
#include "Installer/Installer.h"

namespace stories::install
{
    static constexpr u32 SectorSize = 2048;
    static constexpr const char* Kinds[] = {"mdl", "xtx", "col2", "anim", "extra"};
    static constexpr u32 Signatures[] = {0x6d646c, 0x746578, 0x636f6c32, 0x616e696d, 0x6d646c};

    CResourceDirectory::CResourceDirectory(CISOReader& disc, eStory story)
        : m_Disc(disc), m_Image(disc.Find(story == eStory::LCS ? "MODELS/GTA3PS2.IMG" : "GTA3PS2.IMG")),
          m_Story(story)
    {
        if (story == eStory::LCS)
        {
            ReadLibertyDirectory();
            return;
        }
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

    void CResourceDirectory::ReadLibertyDirectory()
    {
        // SLUS-21423 uses four contiguous fixed-size tables of 20-byte CStreamingInfo records.
        const auto game = m_Disc.GameData();
        constexpr unsigned sizes[]{4900, 1200, 15, 60};
        auto at = Word(game, 0x7c) + 4;
        const auto textures = Word(game, 96);
        for (unsigned k = 0; k < std::size(sizes); ++k)
        {
            for (unsigned id = 0; id < sizes[k]; ++id, at += 20)
            {
                const auto sectors = Word(game, at + 16);
                if (!sectors)
                    continue;
                std::string name;
                if (eResourceType(k) == eResourceType::Texture)
                {
                    Require(id < Word(game, textures + 8), "Invalid LCS texture index");
                    name = NameAt(game, Word(game, textures) + 28 * id + 8, 20);
                }
                m_Entries.push_back({eResourceType(k), id, Word(game, at + 12), sectors, name});
            }
        }
        const auto directory = Word(game, at + 0xb8), table = Word(game, directory);
        const auto capacity = Word(game, directory + 4), count = Word(game, directory + 8);
        Require(count <= capacity && capacity <= 1000 && table <= game.size() - 32 * count,
                "Bad LCS extra directory");
        for (unsigned i = 0; i < count; ++i)
        {
            const auto row = table + 32 * i;
            m_Entries.push_back(
                {eResourceType::Extra, i, Word(game, row), Word(game, row + 4), NameAt(game, row + 8, 24)});
        }
        // The extra directory can alias a complete model entry. Keep source table order for the receipt.
        auto sorted = m_Entries;
        std::stable_sort(sorted.begin(), sorted.end(),
                         [](const auto& a, const auto& b) { return a.sector < b.sector; });
        const tResourceEntry* previous = nullptr;
        Size end = 0;
        for (const auto& entry : sorted)
        {
            const bool alias = previous && previous->type == eResourceType::Model &&
                               entry.type == eResourceType::Extra && previous->sector == entry.sector &&
                               previous->sectors == entry.sectors;
            Require((entry.sector == end || alias) && entry.sectors, "Bad LCS streaming extent");
            end = Size(entry.sector) + entry.sectors;
            previous = &entry;
        }
        Require(end * SectorSize == m_Image.size, "Incomplete LCS archive");
    }

    Bytes CResourceDirectory::VerifyLiberty(const std::function<void()>& poll) const
    {
        constexpr const char* types[]{"mdl", "tex", "col", "anim", "extra"};
        std::ostringstream index;
        index << "type\tslot\tname\tsector\tsectors\tsha256\r\n";
        for (const auto& item : m_Entries)
        {
            poll();
            const auto data = Read(item);
            Require(Word(data, 8) > data.size() - SectorSize, "Unexpected LCS streaming padding");
            index << types[unsigned(item.type)] << '\t' << item.id << '\t' << item.name << '\t' << item.sector
                  << '\t' << item.sectors << '\t' << Hash256(data) << "\r\n";
        }
        return AsBytes(index.str());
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
        if (m_Story == eStory::LCS)
            return VerifyLiberty(poll);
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
