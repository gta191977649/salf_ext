#include "Installer/LcsAnimationConverter.h"
#include "Installer/ResourceDirectory.h"
#include "Installer/TextureConverter.h"
#include "Core/Story.h"
#include <bit>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace stories::install
{
    namespace
    {
        // Untagged PS2 channels store the uppercase node CRC before the final complement.
        std::map<u32, u32> NamedBones()
        {
            const std::pair<u32, const char*> bones[] = {{0, "ROOT"},
                                                         {1, "PELVIS"},
                                                         {2, "SPINE"},
                                                         {3, "SPINE1"},
                                                         {4, "NECK"},
                                                         {5, "HEAD"},
                                                         {21, "BIP01 R CLAVICLE"},
                                                         {22, "R UPPERARM"},
                                                         {23, "R FOREARM"},
                                                         {24, "R HAND"},
                                                         {25, "R FINGER"},
                                                         {31, "BIP01 L CLAVICLE"},
                                                         {32, "L UPPERARM"},
                                                         {33, "L FOREARM"},
                                                         {34, "L HAND"},
                                                         {35, "L FINGER"},
                                                         {41, "L THIGH"},
                                                         {42, "L CALF"},
                                                         {43, "L FOOT"},
                                                         {44, "L TOE0"},
                                                         {51, "R THIGH"},
                                                         {52, "R CALF"},
                                                         {53, "R FOOT"},
                                                         {54, "R TOE0"}};
            std::map<u32, u32> result;
            for (const auto& [tag, name] : bones)
            {
                u32 hash = ~0u;
                for (const char c : std::string_view(name))
                {
                    hash ^= c;
                    for (int i = 0; i < 8; ++i)
                        hash = (hash >> 1) ^ ((hash & 1) ? 0xedb88320u : 0);
                }
                result.emplace(hash, tag);
            }
            return result;
        }

        struct tChannel
        {
            u32 index, flags, count, offset, key, bone;
        };
    } // namespace

    CLcsAnimationConverter::CLcsAnimationConverter(CISOReader& disc, CGameInstaller& task, tBindPose bind)
        : m_Disc(disc), m_Task(task), m_Bind(std::move(bind))
    {
    }

    void CLcsAnimationConverter::Write(const std::string& name, const Bytes& data)
    {
        m_Task.Put(name, data);
        Require(m_Rows
                    .emplace(name, "animation " + m_Task.m_Expected.at(name) + " " + std::to_string(data.size()) +
                                       " " + name + "\n")
                    .second,
                "Duplicate animation output");
    }

    void CLcsAnimationConverter::ReadClip(View data, u32 tree, CAnpBank& bank)
    {
        static const auto named = NamedBones();
        const auto seq = Word(data, tree), count = Word(data, tree + 28) & 65535;
        const double duration = std::bit_cast<float>(Word(data, tree + 32));
        const auto name = NameAt(data, tree + 4, 24);
        Require(count && count <= 256 && duration >= 0 && duration < 540 && seq <= data.size() &&
                    count <= (data.size() - seq) / 12,
                "Invalid LCS animation " + name);
        std::vector<tChannel> channels;
        std::map<u32, u32> counts;
        for (u32 i = 0; i < count; ++i)
        {
            const auto pos = seq + i * 12, meta = Word(data, pos);
            if (!(meta & 1) || !(meta >> 16))
                continue;
            const auto key = Word(data, pos + 8);
            const auto bone = (meta & 16) ? (key & 65535) : (named.contains(key) ? named.at(key) : UINT32_MAX);
            channels.push_back({i, meta & 65535, meta >> 16, Word(data, pos + 4), key, bone});
            ++counts[bone];
        }
        CAnpBank::Tracks tracks;
        std::ostringstream unresolved;
        bool first = true;
        for (const auto& c : channels)
        {
            const bool translated = c.flags & 2;
            if (c.bone == UINT32_MAX || counts.at(c.bone) > 1)
            {
                const auto size = c.count * (translated ? 16 : 10);
                Require(c.offset && c.offset <= data.size() && size <= data.size() - c.offset,
                        "Bad attachment track");
                if (!first)
                    unresolved << ',';
                first = false;
                unresolved << c.index << ':';
                if (c.bone == UINT32_MAX)
                    unresolved << std::hex << std::setfill('0') << std::setw(8) << c.key << std::dec;
                else
                    unresolved << "duplicate-" << c.bone;
                unresolved << '@' << m_Unbound.size();
                Number(m_Unbound, c.flags, 2);
                Number(m_Unbound, c.count, 2);
                Number(m_Unbound, c.key);
                Append(m_Unbound, data.subspan(c.offset, size));
                continue;
            }
            tracks.emplace(c.bone, tMotionTrack::Read(data, c.offset, c.count, translated));
        }
        // PS2 LCS parents thighs to the spine. SA attaches them to the pelvis.
        if (tracks.contains(2))
            for (u32 tag : {41u, 51u})
                if (tracks.contains(tag))
                    tracks.at(tag).Reparent(tracks.at(2), int(std::nearbyint(duration * 60)), m_Bind.at(2),
                                            m_Bind.at(tag));
        m_Index += name + "\t" + std::to_string(tracks.size()) + "\t" + unresolved.str() + "\r\n";
        if (!tracks.empty())
            Require(bank.m_Clips.emplace(name, std::move(tracks)).second, "Duplicate animation " + name);
    }

    void CLcsAnimationConverter::Blocks()
    {
        const auto game = m_Disc.GameData();
        const auto manager = Word(game, 128), trees = Word(game, manager), blocks = Word(game, manager + 4);
        const auto total = Word(game, manager + 8), count = Word(game, manager + 12);
        Require(count <= 60 && total < 65536 && blocks <= game.size() && count <= (game.size() - blocks) / 40,
                "Invalid LCS animation manager");
        const CResourceDirectory dir(m_Disc, eStory::LCS);
        std::map<u32, tResourceEntry> entries;
        for (const auto& e : dir.Entries())
            if (e.type == eResourceType::Animation)
                entries.emplace(e.id, e);
        m_Index = "block\tname\tid\tclip\ttracks\tunresolvedSequences\r\n";
        u32 seen = 0;
        for (u32 i = 0; i < count; ++i)
        {
            const auto at = blocks + 40 * i;
            const auto name = NameAt(game, at, 20);
            m_Task.Report("Converting LCS animation block " + name);
            const auto start = Word(game, at + 28), n = Word(game, at + 32);
            Require(start <= total && n <= total - start, "Invalid LCS clip range");
            Bytes archive;
            if (entries.contains(i))
                archive = dir.Read(entries.at(i));
            CAnpBank bank;
            for (u32 j = 0; j < n; ++j)
            {
                const auto index = start + j;
                m_Index += std::to_string(i) + "\t" + name + "\t" + std::to_string(index) + "\t";
                if (archive.empty())
                    ReadClip(game, trees + 36 * index, bank);
                else
                    ReadClip(archive, Word(archive, 32 + 4 * j), bank);
                ++seen;
            }
            if (!bank.m_Clips.empty())
                Write("anim/blocks/lc" + std::to_string(i) + ".ifp", bank.Encode(name));
        }
        Require(seen == total, "Incomplete LCS animation inventory");
        Write("anim/blocks.tsv", AsBytes(m_Index));
        if (!m_Unbound.empty())
            Write("anim/unbound.bin", m_Unbound);
    }

    void CLcsAnimationConverter::Scenes()
    {
        m_Task.Report("Checking LCS cutscenes");
        const auto extent = m_Disc.Find("ANIM/CUTS.IMG");
        Require(extent.size <= 64 * 1024 * 1024, "Bad cutscene bank");
        const auto index = m_Disc.Read(m_Disc.Find("ANIM/CUTS.DIR"));
        Bytes img(extent.size);
        m_Disc.Fetch(extent.at, img.data(), extent.size);
        std::map<std::string, std::set<std::string>> scenes;
        u32 end = 0;
        std::string rows;
        for (size_t p = 0; p < index.size(); p += 32)
        {
            auto name = NameAt(index, p + 8, 24);
            for (char& c : name)
                if (c >= 'A' && c <= 'Z')
                    c += 32;
            const auto dot = name.find('.');
            Require(dot != std::string::npos && dot > 0, "Bad cutscene filename");
            const auto scene = name.substr(0, dot), ext = name.substr(dot + 1);
            const auto start = Word(index, p), count = Word(index, p + 4);
            Require(start == end && count && (Size(start) + count) * 2048 <= img.size() &&
                        scenes[scene].insert(ext).second,
                    "Invalid CUTS.DIR");
            end += count;
            const auto data = View(img).subspan(start * 2048, count * 2048);
            if (ext == "ifp")
                Require(NameAt(data, 0, 4) == "ANPK" && Word(data, 4) <= data.size() - 8, "Invalid scene IFP");
            else if (ext == "dat")
            {
                const auto comma = std::find(data.begin(), data.end(), ',');
                Require(comma != data.end() && comma != data.begin() &&
                            std::all_of(data.begin(), comma, [](u8 c) { return c >= '0' && c <= '9'; }),
                        "Invalid scene camera");
            }
            else
                Require(ext == "cut" && NameAt(data, 0, 4) == "info", "Invalid scene definition");
            rows += scene + "\t" + ext + "\t" + std::to_string(start) + "\t" + std::to_string(count) + "\r\n";
        }
        for (const auto& [key, files] : scenes)
            Require(files.size() == 3, "Incomplete scene " + key);
        Write("anim/cuts.dir", index);
        Write("anim/cuts.img", img);
        Write("anim/scenes.tsv", AsBytes(rows));
    }

    std::string CLcsAnimationConverter::Convert()
    {
        Blocks();
        Scenes();
        std::string receipt;
        for (const auto& [path, line] : m_Rows)
            receipt += line;
        return receipt;
    }
} // namespace stories::install
