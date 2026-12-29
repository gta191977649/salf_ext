#include "Installer/ModelArchive.h"
#include "Installer/ModelGeometry.h"
#include "Installer/TextureConverter.h"
#include "Installer/VehicleColours.h"
#include <mutex>

namespace stories::install
{
    class CModelArchive
    {
        static constexpr unsigned Sector = 2048;
        Bytes m_Image;
        Bytes m_Directory;
        std::set<std::string> m_Names;
        unsigned m_Count;

    public:
        explicit CModelArchive(unsigned count) : m_Count(count)
        {
            m_Image = AsBytes("VER2");
            m_Image.reserve(80 * 1024 * 1024);
            Number(m_Image, count);
            m_Image.resize((8 + 32 * count + Sector - 1) / Sector * Sector);
        }

        void Add(const std::string& name, View data, u32 type)
        {
            Require(name.size() < 24 && m_Names.insert(name).second && m_Names.size() <= m_Count &&
                        Word(data, 0) == type && Word(data, 4) + 12 == data.size(),
                    "Invalid model archive entry " + name);
            auto sectors = (data.size() + Sector - 1) / Sector;
            Require(sectors && sectors <= 65535, "Oversized model archive entry " + name);
            Number(m_Directory, m_Image.size() / Sector);
            Number(m_Directory, sectors);
            const auto end = m_Directory.size() + 24;
            m_Directory.insert(m_Directory.end(), name.begin(), name.end());
            m_Directory.resize(end);
            const auto next = m_Image.size() + sectors * Sector;
            Append(m_Image, data);
            m_Image.resize(next);
        }

        void Install(CGameInstaller& installer, const fs::path& raw)
        {
            Require(m_Directory.size() == 32 * m_Count, "Incomplete model archive");
            std::copy(m_Directory.begin(), m_Directory.end(), m_Image.begin() + 8);
            if (!raw.empty())
            {
                std::ofstream file(raw, std::ios::binary);
                file.write(reinterpret_cast<const char*>(m_Image.data()), m_Image.size());
                file.close();
                Require(bool(file), "Failed to stage PS2 models");
                return;
            }
            installer.Put("models/gta3.img", m_Image);
            installer.Put("models/gta3.dir", m_Directory);
        }
    };

    void InstallModelArchive(CGameInstaller& installer, const CResourceDirectory& directory, const fs::path& raw)
    {
        // This RW_NULL instance has private global plugin state. Never use the SA renderer here.
        static std::mutex mutex;
        std::lock_guard lock(mutex);
        const auto game = installer.Source().GameData();
        std::map<u32, tResourceEntry> models, textures;
        std::map<std::string, tResourceEntry> extras;
        for (const auto& entry : directory.Entries())
        {
            if (entry.type == eResourceType::Model)
                models.emplace(entry.id, entry);
            if (entry.type == eResourceType::Extra)
                extras.emplace(entry.name, entry);
            if (entry.type == eResourceType::Texture)
                textures.emplace(entry.id, entry);
        }
        struct tSource
        {
            u32 id, texture;
            std::string name;
        };
        std::vector<tSource> selected;
        std::ostringstream report;
        report << "id\ttype\tkey\ttexture\tmodel\tstatus\tstream\tcollision\n";
        for (u32 id = 0; id < Word(game, 56); ++id)
        {
            const auto p = Word(game, Word(game, 60) + id * 4);
            if (!p)
                continue;
            const auto kind = game[p + 16];
            if (kind != 4 && kind != 6 && kind != 7)
                continue;
            auto tx = Word(game, p + 28) >> 16;
            const auto key = Word(game, p + 8);
            std::string stream = "mdl";
            // SLUS-21590 003CB9A0 adds 15 to the special-character index.
            // 003C81B0 resolves both the extra MDL and the texlist by name.
            if (!models.contains(id) && kind == 7 && id >= 15 && id < 25)
            {
                stream = "special0" + std::to_string(id - 15 + 1);
                Require(extras.contains(stream), "missing named character " + stream);
                const auto pool = Word(game, 0x60), items = Word(game, pool), flags = Word(game, pool + 4),
                           count = Word(game, pool + 8);
                Require(items <= game.size() && flags <= game.size() && count <= game.size() - flags &&
                            count <= (game.size() - items) / 28,
                        "bad PS2 texlist pool");
                for (tx = 0; tx < count; ++tx)
                    if (!(game[flags + tx] & 128) && NameAt(game, items + 28 * tx + 8, 20) == stream)
                        break;
                Require(tx < count, "missing named texlist");
                models.emplace(id, extras.at(stream));
            }
            const auto name = kind == 6 ? std::string(VehicleName(key)) : "vcs" + std::to_string(id);
            report << id << '\t' << unsigned(kind) << '\t' << key << '\t' << tx << '\t' << name << '\t';
            if (!models.contains(id))
            {
                Require(!textures.contains(tx), "missing model with indexed texture");
                report << "no-stream";
                stream = "-";
            }
            else if (kind == 4 && !CModelGeometry::HasGeometry(directory.Read(models.at(id)), kind))
                report << "no-geometry";
            else
            {
                Require(textures.contains(tx), "No texture stream for " + name);
                selected.push_back({id, tx, name});
                report << "converted";
            }
            report << '\t' << stream << '\t';
            if (kind == 6)
                report << CModelGeometry::CollisionSource(game, id);
            else
                report << '-';
            report << '\n';
        }
        Require(selected.size() == 310, "Unexpected US model inventory");
        CModelArchive archive(selected.size() * 2);
        CModelGeometry converter(game);
        for (const auto& source : selected)
        {
            installer.Report("Converting " + source.name);
            const auto output = converter.Convert(game, source.id, directory.Read(models.at(source.id)),
                                                  directory.Read(textures.at(source.texture)));
            Require(output.missingTextures.empty(), "Unresolved diffuse texture for " + source.name);
            archive.Add(source.name + ".dff", output.mesh, 16);
            archive.Add("vcs" + std::to_string(source.id) + ".txd", output.textures, 22);
        }
        archive.Install(installer, raw);
        installer.Put(".install/roster.tsv", AsBytes(report.str()));
    }
} // namespace stories::install
