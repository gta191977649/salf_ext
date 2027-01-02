#include "Installer/LcsModelArchive.h"
#include "Installer/LcsModelDecoder.h"
#include "Installer/PedSkin.h"
#include "Installer/RwSection.h"
#include "Installer/TextureConverter.h"
#include "Core/Story.h"
#include <iomanip>
#include <sstream>

namespace stories::install
{
    Bytes CLcsModelArchive::Object(View mesh, u32 model, unsigned damage)
    {
        // SA resolves a normal atomic and, where present, the first damaged LOD.
        const auto name = "lcm" + std::to_string(model);
        std::map<std::string, std::string> labels{{"object_L0", name}};
        if (damage)
            labels["object_L" + std::to_string(damage)] = name + "_dam";
        std::set<u32> frames, kept;
        Bytes out;
        for (const auto& section : tRwSection::Read(tRwSection::Find(mesh, 16)))
        {
            if (section.type == 1)
            {
                Bytes head;
                Number(head, labels.size());
                Require(section.body.size() >= 4, "Truncated LCS clump");
                Append(head, section.body.subspan(4));
                Append(out, Chunk(1, head));
            }
            else if (section.type == 14)
            {
                auto list = tRwSection::Read(section.body);
                Require(!list.empty() && list[0].type == 1 && Word(list[0].body, 0) + 1 == list.size(),
                        "Bad LCS frames");
                Bytes changed;
                Append(changed, list[0].raw);
                for (u32 i = 1; i < list.size(); ++i)
                {
                    Bytes plugins;
                    for (const auto& plugin : tRwSection::Read(list[i].body))
                    {
                        if (plugin.type == 0x253f2fe)
                        {
                            auto it = labels.find(NameAt(plugin.body, 0, plugin.body.size()));
                            if (it != labels.end())
                            {
                                frames.insert(i - 1);
                                Append(plugins, Chunk(plugin.type, AsBytes(it->second)));
                                continue;
                            }
                        }
                        Append(plugins, plugin.raw);
                    }
                    Append(changed, Chunk(3, plugins));
                }
                Append(out, Chunk(14, changed));
            }
            else
            {
                if (section.type == 20)
                {
                    const auto frame = Word(tRwSection::Find(section.body, 1), 0);
                    if (!frames.contains(frame))
                        continue;
                    Require(kept.insert(frame).second, "Duplicate LCS atomic");
                }
                Append(out, section.raw);
            }
        }
        Require(kept == frames && kept.size() == labels.size(), "Missing LCS atomic " + name);
        return Chunk(16, out);
    }

    tBindPose CLcsModelArchive::Convert(CISOReader& disc, const fs::path& root, const std::function<void()>& poll)
    {
        const auto game = disc.GameData();
        const CResourceDirectory directory(disc, eStory::LCS);
        const auto extent = disc.Find("MODELS/GTA3PS2.IMG");
        CDigest digest;
        Bytes buffer(512 * 1024);
        for (u32 pos = 0; pos < extent.size;)
        {
            poll();
            const auto n = std::min<u32>(extent.size - pos, buffer.size());
            disc.Fetch(extent.at + pos, buffer.data(), n);
            digest.Add(buffer.data(), n);
            pos += n;
        }
        Require(digest.Finish() == "6bf0283cde4cff148e498c9d5856a413498e4e694563987c77518cb93a7dad36",
                "Invalid SLUS-21423 model bank");
        const auto texPool = Word(game, 96);
        auto texture = [&](unsigned slot)
        {
            Require(slot < Word(game, texPool + 8), "Unknown LCS dictionary");
            return NameAt(game, Word(game, texPool) + slot * 28 + 8, 20);
        };
        auto lower = [](std::string s)
        {
            for (auto& c : s)
                if (c >= 'A' && c <= 'Z')
                    c += 'a' - 'A';
            return s;
        };
        std::map<std::string, u32> textures;
        unsigned count = 0;
        using Type = eResourceType;
        for (const auto& item : directory.Entries())
        {
            if (item.type == Type::Texture)
                textures[lower(item.name)] = item.id;
            if (item.type == Type::Texture || item.type == Type::Model || item.type == Type::Extra)
                ++count;
        }
        Directories(root, "models");
        Directories(root, ".install");
        const auto path = root / "models/gta3.img";
        Safe(path);
        std::ofstream output(path, std::ios::binary);
        const auto first = (8 + count * 32 + 2047) / 2048;
        output.seekp(first * 2048);
        Bytes index;
        std::ostringstream roster;
        roster << "type\tslot\tname\tclass\tmodelKey\ttextureSlot\ttextureName\tmember\r\n";
        tBindPose bind;
        unsigned sector = first;
        for (const auto& item : directory.Entries())
        {
            if (item.type != Type::Texture && item.type != Type::Model && item.type != Type::Extra)
                continue;
            poll();
            const auto id = item.id;
            auto data = CLcsModelDecoder::Decode(directory.Read(item));
            std::string type, kind, key, txd, member;
            int slot = -1;
            if (item.type == Type::Texture)
            {
                type = "tex";
                member = "lct" + std::to_string(id) + ".txd";
                NormalizeTextureAlpha(data);
            }
            else if (item.type == Type::Model)
            {
                type = "mdl";
                member = "lcm" + std::to_string(id) + ".dff";
                const auto at = Word(game, Word(game, 60) + 4 * id);
                Require(at && at <= game.size() - 56, "Invalid LCS model entry");
                switch (game[at + 16])
                {
                case 1:
                    kind = "object";
                    break;
                case 3:
                    kind = "timed";
                    break;
                case 4:
                    kind = "weapon";
                    break;
                case 6:
                    kind = "vehicle";
                    break;
                case 7:
                    kind = "ped";
                    break;
                default:
                    throw std::runtime_error("Invalid LCS model class");
                }
                std::ostringstream label;
                label << std::hex << std::setfill('0') << std::setw(8) << Word(game, at + 8);
                key = label.str();
                slot = int16_t(Word(game, at + 28) >> 16);
                if (kind == "object" && game[at + 52] > 1)
                    data = Object(data, id, game[at + 54] & 3);
            }
            else
            {
                type = "extra";
                member = "lce" + std::to_string(id) + ".dff";
                const auto it = textures.find(lower(item.name));
                if (it != textures.end())
                    slot = it->second;
                if (item.name.starts_with("player") &&
                    item.name.find_first_not_of("0123456789", 6) == std::string::npos)
                    kind = "player";
            }
            if (slot >= 0)
                txd = texture(slot);
            if (kind == "ped" || kind == "player")
            {
                CPedSkin skin;
                data = skin.Convert(data);
                if (item.type == Type::Extra && item.name == "player")
                    bind = std::move(skin.m_BindPose);
            }
            roster << type << '\t' << id << '\t' << item.name << '\t' << kind << '\t' << key << '\t';
            if (slot >= 0 || type == "mdl")
                roster << slot;
            roster << '\t' << txd << '\t' << member << "\r\n";
            const unsigned sectors = (data.size() + 2047) / 2048;
            Require(sectors && sectors < 65536 && member.size() < 24, "Invalid LCS IMG member");
            Number(index, sector);
            Number(index, sectors);
            const auto end = index.size() + 24;
            index.insert(index.end(), member.begin(), member.end());
            index.resize(end);
            sector += sectors;
            data.resize(sectors * 2048);
            output.write(reinterpret_cast<const char*>(data.data()), data.size());
            Require(bool(output), "Cannot write LCS IMG");
        }
        Require(index.size() == count * 32, "Incomplete LCS IMG index");
        output.seekp(0);
        output.write("VER2", 4);
        output.write(reinterpret_cast<const char*>(&count), 4);
        output.write(reinterpret_cast<const char*>(index.data()), index.size());
        output.close();
        Require(bool(output), "Cannot finish LCS IMG");
        auto write = [&](const fs::path& file, View bytes)
        {
            Safe(file);
            std::ofstream out(file, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            out.close();
            Require(bool(out), "Cannot write LCS model directory");
        };
        write(root / "models/gta3.dir", index);
        write(root / ".install/roster.tsv", AsBytes(roster.str()));
        Require(bind.size() == 3, "Missing player bind pose");
        return bind;
    }
} // namespace stories::install
