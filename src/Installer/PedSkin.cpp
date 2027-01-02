#include "Installer/PedSkin.h"
#include "Installer/RwSection.h"
#include "Installer/TextureConverter.h"
#include <bit>

namespace stories::install
{
    namespace
    {
        constexpr u32 HAnim = 0x11e, NodeName = 0x253f2fe;
        struct tExtra
        {
            u32 tag, parent;
            const char* name;
        };
        constexpr tExtra Extra[] = {{6, 5, "L Brow"},       {7, 5, "R Brow"},     {36, 35, "L Finger01"},
                                    {26, 25, "R Finger01"}, {302, 3, "L breast"}, {301, 3, "R breast"},
                                    {201, 2, "Belly"},      {8, 5, "Jaw"}};

        void Set(Bytes& bytes, size_t at, u32 value)
        {
            Require(at <= bytes.size() && bytes.size() - at >= 4, "Invalid pedestrian frame offset");
            memcpy(bytes.data() + at, &value, 4);
        }
    } // namespace

    void CPedSkin::BuildFrames(View list)
    {
        const auto parts = tRwSection::Read(list);
        Require(parts.size() > 1 && parts.front().type == 1, "Missing ped frame header");
        const auto data = parts.front().body;
        const auto count = Word(data, 0);
        Require(count == parts.size() - 1 && data.size() == 4 + 56ull * count, "Invalid ped frames");
        Bytes frames(data.begin(), data.end());
        std::map<u32, u32> indices, tags;
        std::vector<u32> frameTags(count);
        View hierarchy;
        for (u32 i = 0; i < count; ++i)
        {
            const auto ext = parts[i + 1].body;
            for (const auto& node : tRwSection::Read(ext))
            {
                if (node.type != HAnim)
                    continue;
                const auto key = Word(node.body, 4), n = Word(node.body, 8);
                if (n)
                {
                    Require(hierarchy.empty() && node.body.size() == 20ull + 12ull * n, "Invalid HAnim tree");
                    hierarchy = node.body;
                }
                const auto label = tRwSection::Find(ext, NodeName);
                auto name = NameAt(label, 0, label.size());
                std::replace(name.begin(), name.end(), '_', ' ');
                // VCS uses the same tag for a toe and a forearm in the named 24-bone clump.
                const auto tag = !_stricmp(name.c_str(), "l toe0")     ? 44u
                                 : !_stricmp(name.c_str(), "r toe0")   ? 54u
                                 : !_stricmp(name.c_str(), "l finger") ? 35u
                                 : !_stricmp(name.c_str(), "r finger") ? 25u
                                 : !_stricmp(name.c_str(), "jaw")      ? 8u
                                                                       : key;
                Require(indices.emplace(tag, i).second, "Duplicate ped tag");
                frameTags[i] = tag;
                if (key == tag)
                    tags[key] = tag;
                else
                    tags.try_emplace(key, tag);
            }
        }
        const auto extraCount = std::size(Extra) - indices.count(8);
        Require(!hierarchy.empty() && indices.size() + extraCount == std::size(Bones), "Bad skeleton");
        for (u32 tag : {2u, 41u, 51u})
        {
            const auto at = 4 + 56 * indices.at(tag) + 36;
            for (unsigned i = 0; i < 3; ++i)
                m_BindPose[tag][i] = std::bit_cast<float>(Word(data, at + i * 4));
        }
        for (size_t at = 20; at < hierarchy.size(); at += 12)
        {
            const auto index = Word(hierarchy, at + 4);
            auto tag = tags.at(Word(hierarchy, at));
            if (tags.size() != indices.size() && (index == 19 || index == 23))
            {
                Require(index == Word(hierarchy, at), "Bad named toe index");
                tag = index == 19 ? 44 : 54;
            }
            Require(index < indices.size() && m_OldIndices.emplace(tag, index).second, "Invalid HAnim binding");
        }
        Bytes tree(hierarchy.begin(), hierarchy.begin() + 20);
        Set(tree, 8, std::size(Bones));
        for (u32 i = 0; i < std::size(Bones); ++i)
        {
            const auto [tag, flags] = Bones[i];
            if (m_OldIndices.contains(tag))
                Require(m_Slots.emplace(m_OldIndices.at(tag), i).second, "Duplicate skin index");
            Number(tree, tag);
            Number(tree, i);
            Number(tree, flags);
        }
        Require(m_Slots.size() == indices.size(), "Incomplete skin hierarchy");

        // Move both thighs from the spine to the pelvis, preserving the bind pose.
        const auto spine = 4 + indices.at(2) * 56;
        for (const u32 tag : {41, 51})
        {
            const auto thigh = 4 + indices.at(tag) * 56;
            if (Word(data, thigh + 48) == indices.at(1))
                continue;
            Require(Word(data, thigh + 48) == indices.at(2) && Word(data, spine + 48) == indices.at(1),
                    "Unexpected thigh parent");
            const auto component = [&](u32 at, u32 index)
            { return double(std::bit_cast<float>(Word(data, at + 4 * index))); };
            for (u32 row = 0; row < 4; ++row)
                for (u32 col = 0; col < 3; ++col)
                {
                    double value = 0;
                    for (u32 k = 0; k < 3; ++k)
                        value += component(thigh, 3 * row + k) * component(spine, 3 * k + col);
                    if (row == 3)
                        value += component(spine, 9 + col);
                    Set(frames, thigh + 4 * (3 * row + col), std::bit_cast<u32>(float(value)));
                }
            Set(frames, thigh + 48, indices.at(1));
        }
        Bytes plugins;
        for (u32 i = 1; i < parts.size(); ++i)
        {
            Bytes ext;
            for (const auto& item : tRwSection::Read(parts[i].body))
            {
                if (item.type != HAnim)
                    Append(ext, item.raw);
                else if (item.body.data() == hierarchy.data())
                    Append(ext, Chunk(HAnim, tree));
                else
                {
                    Bytes node(item.body.begin(), item.body.end());
                    Set(node, 4, frameTags[i - 1]);
                    Append(ext, Chunk(HAnim, node));
                }
            }
            Append(plugins, Chunk(3, ext));
        }
        // LCS publishes the unweighted jaw first. The VCS named clump adds it last.
        const bool jawFirst = !indices.contains(8) && tags.size() == indices.size();
        for (size_t i = 0; i < extraCount; ++i)
        {
            const auto& bone = Extra[jawFirst ? (i + extraCount - 1) % extraCount : i];
            for (unsigned j = 0; j < 12; ++j)
                Number(frames, (j == 0 || j == 4 || j == 8) ? 0x3f800000 : 0);
            Number(frames, indices.at(bone.parent));
            Number(frames, 0);
            Bytes node;
            Number(node, 256);
            Number(node, bone.tag);
            Number(node, 0);
            auto ext = Chunk(HAnim, node);
            auto label = AsBytes(bone.name);
            label.push_back(0);
            Append(ext, Chunk(NodeName, label));
            Append(plugins, Chunk(3, ext));
        }
        Set(frames, 0, count + extraCount);
        m_Frames = Chunk(1, frames);
        Append(m_Frames, plugins);
    }

    Bytes CPedSkin::Skin(View raw, u32 vertices) const
    {
        Require(raw.size() >= 4 && vertices && vertices <= raw.size() / 20, "Bad ped skin");
        const auto start = 4u + raw[1], end = start + 4 * vertices, matrices = end + 16 * vertices;
        Require(raw[0] == m_OldIndices.size() && raw.size() == matrices + 64u * raw[0] + 12 &&
                    std::all_of(raw.end() - 12, raw.end(), [](u8 b) { return !b; }),
                "Bad ped weights");
        Bytes output{u8(std::size(Bones)), raw[1], raw[2], 0};
        for (u32 i = 4; i < end; ++i)
            output.push_back(u8(m_Slots.at(raw[i])));
        std::sort(output.begin() + 4, output.begin() + start);
        Append(output, raw.subspan(end, matrices - end));
        for (auto bone : Bones)
        {
            for (const auto& added : Extra)
                if (added.tag == bone.tag && !m_OldIndices.contains(bone.tag))
                    bone.tag = added.parent;
            Append(output, raw.subspan(matrices + 64 * m_OldIndices.at(bone.tag), 64));
        }
        Append(output, raw.last(12));
        return output;
    }

    Bytes CPedSkin::Rebuild(View source, u32 vertices, unsigned depth) const
    {
        Require(depth < 8, "Bad ped clump nesting");
        Bytes result;
        for (const auto& item : tRwSection::Read(source))
        {
            switch (item.type)
            {
            case 14:
                Append(result, Chunk(14, m_Frames));
                break;
            case 3:
            case 15:
            case 26:
                Append(result,
                       Chunk(item.type,
                             Rebuild(item.body, item.type == 15 ? Word(item.body, 20) : vertices, depth + 1)));
                break;
            case 0x116:
                Append(result, Chunk(item.type, Skin(item.body, vertices)));
                break;
            default:
                Append(result, item.raw);
            }
        }
        return result;
    }

    Bytes CPedSkin::Convert(View source)
    {
        m_OldIndices.clear();
        m_BindPose.clear();
        m_Slots.clear();
        const auto body = tRwSection::Find(source, 16);
        BuildFrames(tRwSection::Find(body, 14));
        return Chunk(16, Rebuild(body, 0, 0));
    }
} // namespace stories::install
