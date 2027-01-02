#include "Installer/WorldArchive.h"
#include "Installer/StoryArchive.h"
#include "Installer/StoryLights.h"
#include "Installer/Installer.h"
#include <algorithm>
#include <cctype>

namespace stories::install
{
    namespace
    {
        std::string Lower(std::string value)
        {
            for (auto& c : value)
                c = char(std::tolower(static_cast<unsigned char>(c)));
            return value;
        }

        void SetWord(Bytes& dest, size_t at, u32 value)
        {
            Require(at <= dest.size() && dest.size() - at >= 4, "Invalid IMG field");
            memcpy(dest.data() + at, &value, 4);
        }

        void SetName(Bytes& dest, size_t at, size_t width, const std::string& name)
        {
            Require(at <= dest.size() && dest.size() - at >= width && name.size() < width, "Invalid IMG name");
            memset(dest.data() + at, 0, width);
            memcpy(dest.data() + at, name.data(), name.size());
        }
    } // namespace

    void CWorldArchive::Bind(const fs::path& work, bool liberty)
    {
        auto original = work / "data/maps/slots/models.tsv";
        if (!fs::exists(original))
            original = work / "data/maps/models.tsv";
        std::ifstream before(original), after(work / "data/full/bindings.tsv");
        std::map<int, std::string> objects;
        std::string role, old, name, hash, label;
        int source, slot;
        while (after >> role >> source >> slot >> old >> name >> hash >> label)
        {
            if (role == "weapon")
            {
                Require(liberty && objects.contains(source), "Missing LCS weapon clump");
                m_Weapons.emplace_back(name + ".dff", objects.at(source) + ".dff");
                continue;
            }
            std::string kind, alias, stem, key, text;
            int id, index;
            Require(before >> kind >> id >> index >> alias >> stem >> key >> text && kind == role &&
                        id == source && index == slot && key == hash && text == label,
                    "Inconsistent world bindings");
            if (stem != name)
                Require(alias == name && stem == old && m_Aliases.emplace(stem, name).second,
                        "Ambiguous world binding " + stem);
            if (role == "object")
                objects[source] = name;
        }
        Require(after.eof() && (before >> std::ws).eof() && liberty == !m_Weapons.empty(),
                "Incomplete world bindings");
    }

    void CWorldArchive::RenameFrame(Bytes& data, const std::string& old, const std::string& name) const
    {
        // Single-frame clumps carry the node name inside the frame-list extension.
        const auto size = Word(data, 4);
        Require(size <= data.size() - 12 && size >= 132 + old.size() && Word(data, 0) == 16 &&
                    Word(data, 36) == 14 && Word(data, 120) == 3 && Word(data, 132) == 0x253f2fe &&
                    Word(data, 136) == old.size() && NameAt(data, 144, old.size()) == old,
                "Unexpected world frame " + old);
        data.resize(size + 12);
        for (const auto at : {4, 40, 124, 136})
        {
            const auto length = Word(data, at);
            Require(length >= old.size() && length <= size, "Bad frame extension");
            SetWord(data, at, length - old.size() + name.size());
        }
        data.erase(data.begin() + 144, data.begin() + 144 + old.size());
        data.insert(data.begin() + 144, name.begin(), name.end());
    }

    void CWorldArchive::RenameCollisions(Bytes& data) const
    {
        size_t pos = 0;
        while (pos + 8 <= data.size() && Word(data, pos))
        {
            const auto size = Word(data, pos + 4);
            Require(NameAt(data, pos, 4) == "COL3" && size >= 24 && size <= data.size() - pos - 8,
                    "Invalid world collision block");
            auto alias = m_Aliases.find(Lower(NameAt(data, pos + 8, 22)));
            if (alias != m_Aliases.end())
                SetName(data, pos + 8, 22, alias->second);
            pos += size + 8;
        }
        Require(pos && std::all_of(data.begin() + pos, data.end(), [](u8 n) { return !n; }), "Bad COL3 padding");
        data.resize(pos);
    }

    void CWorldArchive::World(const fs::path& work, bool liberty, const std::function<void()>& poll) const
    {
        CImgArchive source(work / "models/world.img");
        const auto& dir = source.Directory();
        std::vector<std::string> members, collisions;
        for (size_t at = 8; at < dir.size(); at += 32)
        {
            Require(Word(dir, at + 4) <= 65535, "Compressed world archive");
            const auto name = NameAt(dir, at + 8, 24);
            (!liberty && Lower(name).ends_with(".col") ? collisions : members).push_back(name);
        }
        Require(liberty || !collisions.empty(), "Missing VCS world collisions");
        const size_t count = members.size() + !collisions.empty() + m_Weapons.size();
        CStoryArchive archive(work / "models/full/world.img", count);
        for (const auto& key : members)
        {
            poll();
            auto data = source.ReadMember(key);
            auto name = Lower(key);
            if (name.ends_with(".dff"))
            {
                const auto alias = m_Aliases.find(name.substr(0, name.size() - 4));
                if (alias != m_Aliases.end())
                {
                    RenameFrame(data, alias->first, alias->second);
                    name = alias->second + ".dff";
                }
            }
            else if (name.ends_with(".col"))
                RenameCollisions(data);
            archive.Add(name, data);
        }
        if (!collisions.empty())
        {
            // SA has only one free world collision slot alongside its stock and auxiliary packs.
            Bytes combined;
            for (const auto& key : collisions)
            {
                poll();
                auto data = source.ReadMember(key);
                RenameCollisions(data);
                Require(combined.size() + data.size() <= 65535 * 2048, "World COL3 overflow");
                combined.insert(combined.end(), data.begin(), data.end());
            }
            archive.Add(Lower(collisions.front()), combined);
        }
        if (liberty)
        {
            CImgArchive objects(work / "models/slots/gta3.img");
            for (const auto& [name, key] : m_Weapons)
            {
                poll();
                auto data = objects.ReadMember(key);
                Require(Word(data, 0) == 16 && Word(data, 4) <= data.size() - 12, "Bad LCS weapon clump");
                archive.Add(name, data);
            }
        }
        archive.Close();
    }

    void CWorldArchive::Prepare(const fs::path& sourcePath, const fs::path& work,
                                const std::map<std::string, std::string>& aliases, CStoryLights& lights,
                                const std::function<void()>& poll)
    {
        CWorldArchive plan;
        plan.m_Aliases = aliases;
        CImgArchive input(sourcePath);
        const auto names = CStoryArchive::Names(input.Directory());
        CStoryArchive out(work / "models/world.img", names.size());
        for (const auto& key : names)
        {
            poll();
            auto data = input.ReadMember(key);
            auto name = Lower(key);
            lights.Attach(name, data);
            if (name.ends_with(".dff"))
            {
                auto entry = aliases.find(name.substr(0, name.size() - 4));
                if (entry != aliases.end())
                {
                    plan.RenameFrame(data, entry->first, entry->second);
                    name = entry->second + ".dff";
                }
            }
            else if (name.ends_with(".col"))
                plan.RenameCollisions(data);
            out.Add(name, data);
        }
        out.Close();
    }

    void CWorldArchive::ViceWeapons(const fs::path& root, const fs::path& work, const std::function<void()>& poll)
    {
        std::ifstream ide(root / "data/default.ide");
        std::map<std::string, std::string> weapons;
        std::set<std::string> targets;
        for (std::string line; std::getline(ide, line);)
        {
            std::replace(line.begin(), line.end(), ',', ' ');
            std::istringstream row(line);
            int slot;
            std::string model, texture;
            if (!(row >> slot >> model >> texture) || !Lower(texture).starts_with("vcs") || texture.size() <= 3 ||
                texture.find_first_not_of("0123456789", 3) != std::string::npos)
                continue;
            const auto target = "vw" + texture.substr(3) + ".dff";
            Require(targets.insert(target).second && weapons.emplace(Lower(model) + ".dff", target).second,
                    "Duplicate VCS weapon key");
        }
        Require(ide.eof() && weapons.size() == 38, "Incomplete VCS weapon definitions");
        const auto source = work / "models/slots/gta3.img", target = work / "models/full/gta3.img";
        auto index = CImgArchive(source).Directory();
        for (size_t at = 8; at < index.size(); at += 32)
        {
            auto key = Lower(NameAt(index, at + 8, 24));
            Require(!targets.contains(key), "VCS weapon name collision");
            if (auto weapon = weapons.extract(key); !weapon.empty())
                SetName(index, at + 8, 24, weapon.mapped());
        }
        Require(weapons.empty(), "Missing VCS weapons");
        Safe(target);
        std::ifstream in(source, std::ios::binary);
        std::ofstream out(target, std::ios::binary);
        out.write(reinterpret_cast<const char*>(index.data()), index.size());
        in.seekg(index.size());
        Bytes buffer(1024 * 1024);
        for (Size left = fs::file_size(source) - index.size(); left;)
        {
            poll();
            auto n = std::min<Size>(left, buffer.size());
            Require(in.read(reinterpret_cast<char*>(buffer.data()), n) &&
                        out.write(reinterpret_cast<const char*>(buffer.data()), n),
                    "Cannot stage VCS models");
            left -= n;
        }
        out.close();
        Require(bool(out), "Incomplete VCS archive");
    }

    void CWorldArchive::Convert(const fs::path& root, const fs::path& work, bool liberty,
                                const std::function<void()>& poll)
    {
        CWorldArchive archive;
        Directories(work, "models/full");
        archive.Bind(work, liberty);
        archive.World(work, liberty, poll);
        if (!liberty)
            ViceWeapons(root, work, poll);
    }
} // namespace stories::install
