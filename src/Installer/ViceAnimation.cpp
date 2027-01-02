#include "Installer/ViceAnimation.h"
#include "Installer/ViceActors.h"
#include "Installer/AnimationConverter.h"
#include "Installer/Installer.h"
#include "Installer/TextureConverter.h"
#include "Core/Story.h"

namespace stories::install
{
    namespace
    {
        using namespace motion;
        using Tracks = CAnpBank::Tracks;

        std::vector<std::pair<std::string, View>> Records(View bank)
        {
            Require(bank.size() >= 36 && NameAt(bank, 0, 4) == "ANP3" && Word(bank, 4) == bank.size() - 8,
                    "Invalid host ped.ifp");
            std::vector<std::pair<std::string, View>> clips;
            size_t at = 36;
            for (u32 i = 0; i < Word(bank, 32); ++i)
            {
                const auto count = Word(bank, at + 24), size = Word(bank, at + 28);
                const auto len = 36ull + 36ull * count + size;
                Require(count && len <= bank.size() - at, "Invalid ANP3 clip");
                clips.emplace_back(CViceActors::Lower(NameAt(bank, at, 24)), bank.subspan(at, len));
                at += len;
            }
            Require(at == bank.size(), "Invalid ANP3 length");
            return clips;
        }

        tRotation Neutral(View source)
        {
            for (const auto& [name, clip] : Records(source))
            {
                if (name != "idle_stance")
                    continue;
                size_t p = 36;
                for (u32 i = 0; i < Word(clip, 24); ++i)
                {
                    const auto kind = Word(clip, p + 24), count = Word(clip, p + 28), tag = Word(clip, p + 32);
                    p += 36;
                    const auto stride = kind == 3 ? 10u : 16u;
                    Require((kind == 3 || kind == 4) && count && count <= (clip.size() - p) / stride,
                            "Bad idle_stance");
                    if (tag == 8)
                    {
                        tRotation q;
                        for (u32 a = 0; a < 4; ++a)
                            q[a] = int16_t(Word(clip, p + a * 2) & 65535);
                        const auto norm = std::sqrt(Dot(q, q));
                        Require(norm > 4093 && norm < 4099, "Bad host jaw");
                        for (u32 j = 1; j < count; ++j)
                            Require(!memcmp(clip.data() + p, clip.data() + p + stride * j, 8),
                                    "Animated host jaw rest");
                        return Unit(q);
                    }
                    p += stride * count;
                }
            }
            throw std::runtime_error("Missing host idle_stance jaw");
        }

        void RetargetJaw(Tracks& tracks, const tRotation& target, int end)
        {
            if (!tracks.contains(8))
            {
                if (tracks.contains(0) && tracks.contains(1) && tracks.contains(2) && tracks.contains(5) &&
                    tracks.contains(41) && tracks.contains(51))
                    tracks[8] = {false, {{0, target}, {end, target}}, true};
                return;
            }
            auto& jaw = tracks.at(8);
            Require(!jaw.translated, "Translated VCS jaw");
            // Preserve offsets relative to the first key for head-only expressions.
            tRotation prev{};
            for (auto& key : jaw.keys)
            {
                const double sign = Dot(prev, key.rotation) < 0 ? -1. : 1.;
                prev = key.rotation;
                for (auto& v : key.rotation)
                    v = std::nearbyint(v * 4096 * sign);
                if (sign < 0)
                    for (auto& v : prev)
                        v = -v;
            }
            auto rest = Unit({0, 1, 0, 1});
            auto first = Unit(jaw.keys.front().rotation);
            if (std::abs(Dot(first, rest)) < .9)
            {
                rest = first;
                for (const auto& key : jaw.keys)
                    Require(key.rotation == jaw.keys.front().rotation ||
                                (tracks.size() <= 3 && std::abs(Dot(first, key.rotation)) > 4096 * .98),
                            "Unsupported jaw reference");
            }
            const auto basis = Rotate({-rest[0], -rest[1], -rest[2], rest[3]}, target);
            for (auto& key : jaw.keys)
                key.rotation = Rotate(key.rotation, basis);
        }

        Tracks ReadPose(View data, u32 tree, const tRotation& neutral)
        {
            const auto seq = Word(data, tree), count = Word(data, tree + 28) & 65535;
            const double seconds = std::bit_cast<float>(Word(data, tree + 32));
            Require(count && count <= 256 && seq <= data.size() && count <= (data.size() - seq) / 12 &&
                        seconds >= 0 && seconds < 540,
                    "Invalid VCS animation");
            const int end = int(std::nearbyint(seconds * 60));
            static const std::map<u32, u32> tags{{6, 8}, {2000, 35}, {2001, 25}, {2002, 44}, {2003, 54}};
            Tracks tracks;
            for (u32 i = 0; i < count; ++i)
            {
                const auto p = seq + 12 * i, meta = Word(data, p), tag = Word(data, p + 8) & 65535;
                if (!(meta & 1) || !(meta >> 16))
                    continue;
                const auto bone = tags.contains(tag) ? tags.at(tag) : tag;
                Require(
                    tracks.emplace(bone, tMotionTrack::Read(data, Word(data, p + 4), meta >> 16, meta & 2)).second,
                    "Duplicate VCS pose track");
            }
            for (auto& [tag, track] : tracks)
            {
                auto& keys = track.keys;
                if (keys.back().tick > end)
                {
                    Require(!tracks.contains(0) && keys.size() > 1 && keys[keys.size() - 2].tick <= end,
                            "Bad VCS pose duration");
                    keys.back().tick = end;
                }
                if (keys.back().tick < end)
                {
                    keys.push_back(keys.back());
                    keys.back().tick = end;
                }
            }
            if (tracks.contains(2))
                for (u32 tag : {41, 51})
                    if (tracks.contains(tag))
                    {
                        Require(!tracks.at(2).translated && !tracks.at(tag).translated, "Translated VCS thigh");
                        tracks.at(tag).Reparent(tracks.at(2), end, {}, {});
                    }
            RetargetJaw(tracks, neutral, end);
            return tracks;
        }
    } // namespace

    CViceAnimation::CViceAnimation(View game, const fs::path& host)
        : m_Host(SmallFile(host / "anim/ped.ifp")), m_Neutral(Neutral(m_Host))
    {
        auto catalog = ConvertAssociations(game);
        std::istringstream input(std::string(catalog.begin(), catalog.end()));
        u32 flags, ordinal;
        std::string style;
        tAssociation row;
        while (input >> row.group >> row.action >> flags >> row.name >> style >> row.block >> row.clip >> ordinal)
        {
            row.block = CViceActors::Lower(row.block);
            m_Styles.emplace(row.group,
                             std::pair{CViceActors::Lower(style), row.block == "ped" ? "man" : row.block});
            m_Catalog.push_back(row);
        }
        Require(input.eof() && !m_Catalog.empty(), "Bad VCS animation catalog");
    }

    Bytes CViceAnimation::Convert(CISOReader& disc, const std::set<u32>& groups, const fs::path& out,
                                  const std::function<void()>& poll) const
    {
        auto game = disc.GameData();
        const auto tail = Word(game, 128) + 200 * 52 + 990 * 56, trees = Word(game, tail + 12),
                   blocks = Word(game, tail + 16), count = Word(game, tail + 24);
        Require(blocks <= game.size() && count <= (game.size() - blocks) / 48, "Bad VCS animation blocks");
        CResourceDirectory dir(disc, eStory::VCS);
        std::map<u32, tResourceEntry> streamed;
        for (const auto& entry : dir.Entries())
            if (entry.type == eResourceType::Animation)
                streamed.emplace(entry.id, entry);
        std::map<std::string, std::string> moves;
        CAnpBank poses;
        for (u32 i = 0; i < count; ++i)
        {
            auto p = blocks + 48 * i;
            auto block = CViceActors::Lower(NameAt(game, p, 20));
            if (!std::ranges::any_of(m_Catalog, [&](const auto& r) { return r.block == block; }))
                continue;
            poll();
            const auto first = Word(game, p + 28), n = Word(game, p + 32);
            Bytes archive;
            if (!Word(game, p + 20))
                archive = dir.Read(streamed.at(i));
            View data = archive.empty() ? game : View(archive);
            std::map<std::string, u32> offsets;
            Require(n <= data.size() / 4 && (!archive.empty() || first + Size(n) <= game.size() / 40),
                    "Invalid VCS animation count");
            for (u32 j = 0; j < n; ++j)
            {
                const auto ptr = archive.empty() ? trees + (first + j) * 40 : Word(data, 32 + 4 * j);
                offsets[CViceActors::Lower(NameAt(data, ptr + 4, 24))] = ptr;
            }
            for (const auto& row : m_Catalog)
            {
                if (row.block != block)
                    continue;
                Require(offsets.contains(row.name), "Missing VCS motion " + block + "/" + row.name);
                poses.m_Clips.emplace(row.clip, ReadPose(data, offsets.at(row.name), m_Neutral));
                if (groups.contains(row.group) &&
                    (row.action == 2 || row.action == 4 || row.action == 5 || row.action == 6))
                    moves.emplace((block == "ped" ? "" : block + "_") + row.name, row.clip);
            }
        }
        Require(poses.m_Clips.size() == m_Catalog.size(), "Incomplete VCS poses");
        auto bank = poses.Encode("vcposes");
        std::map<std::string, View> clips;
        for (auto [name, clip] : Records(bank))
            clips.emplace(name, clip);
        Bytes ped(m_Host.begin(), m_Host.begin() + 36);
        std::set<std::string> used;
        for (auto [name, clip] : Records(m_Host))
        {
            Append(ped, clip.first(24));
            if (moves.contains(name))
            {
                clip = clips.at(moves.at(name));
                used.insert(name);
            }
            Append(ped, clip.subspan(24));
        }
        for (auto key : {"walk_civi", "run_player", "walk_player", "idle_stance"})
            Require(used.contains(key), std::string("Missing VCS locomotion ") + key);
        const u32 length = ped.size() - 8;
        memcpy(ped.data() + 4, &length, 4);
        CViceActors::Write(out / "anim/ped.ifp", ped);
        return bank;
    }
} // namespace stories::install
