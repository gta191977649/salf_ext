#include "Installer/LcsWorldBank.h"
#include "Installer/CollisionConverter.h"
#include "Installer/PackageTables.h"
#include "Installer/ResourceDirectory.h"
#include "Installer/TextureConverter.h"
#include "Core/Story.h"

namespace stories::install
{
    CLcsWorldBank::CLcsWorldBank(CISOReader& disc, const fs::path& output)
        : m_Disc(disc), m_Game(disc.GameData()), m_Output(output)
    {
    }

    void CLcsWorldBank::Write(const fs::path& name, View data) const
    {
        Safe(m_Output / name);
        std::ofstream stream(m_Output / name, std::ios::binary);
        stream.write(reinterpret_cast<const char*>(data.data()), data.size());
        stream.close();
        Require(stream.good() && !data.empty(), "Cannot write LCS world bank " + name.string());
    }

    void CLcsWorldBank::Convert() const
    {
        Directories(m_Output.parent_path(), m_Output.filename());
        Write("ferry.dat", CPackageTables::Ferry(m_Game));
        PedestrianGroups();
        Entities();
        Streamed();
        Resident();
    }

    void CLcsWorldBank::PedestrianGroups() const
    {
        const auto groups = Word(m_Game, 0x20 + 37 * 4);
        Require(groups <= m_Game.size() && m_Game.size() - groups >= 37 * 64, "Invalid LCS pedestrian table");
        std::string rows;
        for (u32 group = 0; group < 37; ++group)
        {
            for (u32 i = 0; i < 16; ++i)
            {
                const auto model = Word(m_Game, groups + group * 64 + i * 4);
                Require(model > 0 && model < 130, "Invalid LCS pedestrian group");
                if (i)
                    rows += '\t';
                rows += std::to_string(model);
            }
            rows += "\r\n";
        }
        Write("pedgrp.dat", AsBytes(rows));
    }

    void CLcsWorldBank::Entities() const
    {
        std::string rows = "pool\tslot\tmodel\tlevel\tarea\tmatrix\r\n";
        // SLUS-21423 building, treadable and dummy pools contain 96-byte entities.
        for (u32 pool = 0; pool < 3; ++pool)
        {
            const auto p = Word(m_Game, 36 + pool * 4);
            Require(p <= m_Game.size() && m_Game.size() - p >= 12, "Invalid LCS entity pool");
            const auto objects = Word(m_Game, p), flags = Word(m_Game, p + 4), count = Word(m_Game, p + 8);
            Require(objects <= m_Game.size() && count <= (m_Game.size() - objects) / 96 &&
                        flags <= m_Game.size() && count <= m_Game.size() - flags,
                    "Invalid LCS entity table");
            for (u32 slot = 0; slot < count; ++slot)
            {
                if (m_Game[flags + slot] & 128)
                    continue;
                const auto at = objects + slot * 96;
                const auto model = Word(m_Game, at + 88) & 65535;
                Require(model < Word(m_Game, 56), "Invalid LCS entity model");
                rows += std::to_string(pool) + "\t" + std::to_string(slot) + "\t" + std::to_string(model) + "\t" +
                        std::to_string(m_Game[at + 90]) + "\t" + std::to_string(m_Game[at + 91]);
                for (u32 field = 0; field < 16; ++field)
                    rows += "\t" + CPackageTables::Real(m_Game, at + 4 * field);
                rows += "\r\n";
            }
        }
        Write("entities.tsv", AsBytes(rows));
    }

    void CLcsWorldBank::Streamed() const
    {
        CResourceDirectory directory(m_Disc, eStory::LCS);
        Bytes archive;
        std::string index = "bank\tmodel\toffset\tsize\r\n";
        for (const auto& entry : directory.Entries())
        {
            if (entry.type != eResourceType::Collision)
                continue;
            const auto data = directory.Read(entry);
            Require(NameAt(data, 0, 4) == "2loc", "Invalid LCS collision bank");
            for (size_t at = 32; Word(data, at) != 0xffffffff; at += 8)
            {
                const auto slot = Word(data, at);
                Require(slot < Word(m_Game, 56), "Invalid LCS streamed collision model");
                const auto record =
                    ConvertStoriesWorldCollision(data, Word(data, at + 4), "lco" + std::to_string(slot));
                if (record.empty())
                    continue;
                index += std::to_string(entry.id) + "\t" + std::to_string(slot) + "\t" +
                         std::to_string(archive.size()) + "\t" + std::to_string(record.size()) + "\r\n";
                Append(archive, record);
            }
        }
        Write("city.col", archive);
        Write("collisions.tsv", AsBytes(index));
    }

    void CLcsWorldBank::Resident() const
    {
        const auto count = Word(m_Game, 56), table = Word(m_Game, 60);
        Require(table <= m_Game.size() && count <= (m_Game.size() - table) / 4, "Bad LCS model table");
        Bytes archive;
        for (u32 slot = 0; slot < count; ++slot)
        {
            const auto model = Word(m_Game, table + 4 * slot);
            if (!model)
                continue;
            Require(model <= m_Game.size() && m_Game.size() - model >= 24, "Invalid LCS resident model");
            const auto type = m_Game[model + 16];
            const auto collision = Word(m_Game, model + 20);
            if (!collision || (type != 1 && type != 3 && type != 4))
                continue;
            const auto record = ConvertStoriesWorldCollision(m_Game, collision, "lcm" + std::to_string(slot));
            if (!record.empty())
                Append(archive, record);
        }
        Write("resident.col", archive);
    }
} // namespace stories::install
