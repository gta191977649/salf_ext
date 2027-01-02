#include "Installer/CastConverter.h"
#include "Installer/Installer.h"
#include "Installer/TextureConverter.h"
#include "Installer/RwSection.h"
#include "Core/Story.h"
#include <sstream>

namespace stories::install
{
    namespace
    {
        std::string Fold(std::string text)
        {
            for (char& c : text)
                if (c >= 'A' && c <= 'Z')
                    c += 32;
            return text;
        }
    } // namespace

    CCastConverter::CCastConverter(CISOReader& disc, fs::path input, std::function<void()> poll)
        : m_Disc(disc), m_Input(std::move(input)), m_Poll(std::move(poll))
    {
    }

    std::set<std::string> CCastConverter::Actors() const
    {
        const auto index = SmallFile(m_Input / "cuts.dir");
        std::ifstream file(m_Input / "cuts.img", std::ios::binary);
        Require(file && index.size() % 32 == 0, "Bad VCS cutscene index");
        std::set<std::string> actors;
        for (size_t row = 0; row < index.size(); row += 32)
        {
            const auto name = Fold(NameAt(index, row + 8, 24));
            // Match the published animation bank. INTRO.CUT is a PS2 tester stub.
            if (!name.ends_with(".cut") || name == "intro.cut")
                continue;
            const auto sectors = Word(index, row + 4);
            Require(sectors && sectors <= 512, "Bad cast extent");
            Bytes data(sectors * 2048);
            file.seekg(Size(Word(index, row)) * 2048);
            Require(bool(file.read(reinterpret_cast<char*>(data.data()), data.size())), "Short cast table");
            std::istringstream lines(Fold(NameAt(data, 0, data.size())));
            bool active = false;
            for (std::string line; std::getline(lines, line);)
            {
                std::erase_if(line, [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
                if (!active)
                {
                    active = line == "model";
                    continue;
                }
                if (line == "end")
                    break;
                const auto first = line.find(',');
                if (first == std::string::npos)
                    continue;
                auto model = line.substr(first + 1, line.find(',', first + 1) - first - 1);
                Require(!model.empty() &&
                            model.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos,
                        "Bad cutscene model name");
                actors.insert(model);
            }
        }
        Require(!actors.empty(), "Missing actor records");
        return actors;
    }

    void CCastConverter::Write(const std::string& name, View data) const
    {
        const auto dest = m_Input / "cast" / name;
        Safe(dest);
        std::ofstream file(dest, std::ios::binary);
        file.write(reinterpret_cast<const char*>(data.data()), data.size());
        file.close();
        Require(bool(file), "Failed to stage VCS cast " + name);
    }

    void CCastConverter::Convert()
    {
        Directories(m_Input, "cast");
        auto actors = Actors();
        CResourceDirectory dir(m_Disc, eStory::VCS);
        std::lock_guard lock(CModelGeometry::Mutex());
        CModelGeometry geometry(m_Disc.GameData());
        struct tActor
        {
            u32 sector;
            std::set<std::string> materials;
        };
        std::map<std::string, tActor> meshes;
        std::set<std::string> required;
        for (const auto& e : dir.Entries())
        {
            if (e.type != eResourceType::Extra)
                continue;
            const auto name = Fold(e.name);
            if (!actors.erase(name))
                continue;
            m_Poll();
            auto actor = geometry.DecodeActor(dir.Read(e));
            Write(name + ".dff", actor.mesh);
            required.insert(actor.missingTextures.begin(), actor.missingTextures.end());
            meshes.emplace(name, tActor{e.sector, std::move(actor.missingTextures)});
        }
        if (!actors.empty())
            throw std::runtime_error("Unresolved VCS actor " + *actors.begin());
        // The same texture name can be used by several actors. Preserve the disc order
        // inside a dictionary and resolve duplicate names by distance from the model.
        struct tRaster
        {
            std::string name;
            Bytes data;
        };
        std::map<u32, std::vector<tRaster>> banks;
        for (const auto& e : dir.Entries())
        {
            if (e.type != eResourceType::Texture)
                continue;
            m_Poll();
            auto data = dir.Read(e);
            bool wanted = false;
            const auto end = Word(data, 12);
            for (u32 p = Word(data, 40), count = 0; p != 40; p = Word(data, p))
            {
                Require(p >= 40 && p <= end - 40 && ++count <= end / 40, "Invalid actor dictionary");
                if (required.contains(Fold(NameAt(data, p + 8, 32))))
                {
                    wanted = true;
                    break;
                }
            }
            if (!wanted)
                continue;
            auto txd = CModelGeometry::DecodeTextures(std::move(data));
            NormalizeTextureAlpha(txd);
            for (const auto& item : tRwSection::Read(tRwSection::Find(txd, 22)))
            {
                if (item.type != 21)
                    continue;
                auto key = Fold(NameAt(item.body, 20, 32));
                if (required.contains(key))
                    banks[e.sector].push_back({key, Bytes(item.raw.begin(), item.raw.end())});
            }
        }

        for (auto& [name, actor] : meshes)
        {
            m_Poll();
            std::vector<u32> order;
            for (const auto& [sector, bank] : banks)
                order.push_back(sector);
            std::stable_sort(
                order.begin(), order.end(), [&](u32 a, u32 b)
                { return std::abs(int(a) - int(actor.sector)) < std::abs(int(b) - int(actor.sector)); });
            Bytes body = Chunk(1, Bytes{0, 0, 2, 0});
            for (const auto sector : order)
                for (const auto& raster : banks.at(sector))
                    if (actor.materials.erase(raster.name))
                    {
                        Append(body, raster.data);
                        Require(++body[12] != 0, "Actor texture count overflow");
                    }
            // Resident vehicle materials live in GAME.DTZ, outside the streaming archive.
            const auto game = m_Disc.GameData();
            for (const auto& key : actor.materials)
            {
                const auto marker = key + '\0';
                const auto found = std::search(game.begin(), game.end(), marker.begin(), marker.end());
                Require(found != game.end() && found - game.begin() >= 16,
                        "Missing resident actor material " + key);
                const auto raster = Word(game, found - game.begin() - 16);
                const auto flags = Word(game, raster + 12);
                Require((flags & 63) <= 9 && ((flags >> 6) & 63) <= 9 && (flags >> 20) == 1,
                        "Unsupported actor raster");
                const auto w = 1u << (flags & 63), h = 1u << ((flags >> 6) & 63);
                auto image = Dictionary(key, Raster(game, raster, w, h), w, h);
                // The native actor materials use linear filtering and wrap on both axes.
                image[57] = 0x11;
                Append(body, View(image).subspan(28, image.size() - 40));
                Require(++body[12] != 0, "Actor texture count overflow");
            }
            Append(body, Chunk(3, {}));
            Write(name + ".txd", Chunk(22, body));
        }
    }
} // namespace stories::install
