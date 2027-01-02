#include "Installer/LcsMediaConverter.h"
#include "Installer/LcsModelDecoder.h"
#include "Installer/TextureConverter.h"
#include "Core/Story.h"
extern "C"
{
#include "../../vendor/puff/puff.h"
}

namespace stories::install
{
    CLcsMediaConverter::CLcsMediaConverter(CISOReader& disc, fs::path root, std::function<void()> poll)
        : m_Disc(disc), m_Work(std::move(root)), m_Poll(std::move(poll))
    {
    }

    void CLcsMediaConverter::Write(const fs::path& relative, View data)
    {
        Directories(m_Work, relative.parent_path());
        Safe(m_Work / relative);
        std::ofstream out(m_Work / relative, std::ios::binary);
        out.write(reinterpret_cast<const char*>(data.data()), data.size());
        out.close();
        Require(bool(out), "Cannot stage LCS media " + relative.string());
    }

    void CLcsMediaConverter::Texture(const fs::path& name, Bytes data)
    {
        m_Poll();
        Require(Word(data, 0) == 0x746578 && Word(data, 8) == data.size(), "Unexpected LCS texture stream");
        auto out = CLcsModelDecoder::Decode(std::move(data));
        NormalizeTextureAlpha(out);
        Write(name, out);
    }

    void CLcsMediaConverter::Textures()
    {
        for (const auto& [name, extent] : m_Disc.Members("SPLASH"))
        {
            auto stem = name.substr(0, name.find('.'));
            for (auto& c : stem)
                c = char(std::tolower(static_cast<unsigned char>(c)));
            Require(extent.size < 4 * 1024 * 1024 && !stem.empty(), "Bad LCS splash dictionary");
            Texture("textures/txd/" + stem + ".txd", m_Disc.Read(extent));
        }
        const auto game = m_Disc.GameData();
        for (unsigned slot : {212, 220})
        {
            const auto start = Word(game, slot);
            Require(start < game.size() - 6, "Bad LCS UI texture pointer");
            Bytes raw(4 * 1024 * 1024);
            unsigned long length = raw.size(), input = game.size() - start - 2;
            Require(puff(raw.data(), &length, game.data() + start + 2, &input) == 0, "Invalid LCS UI dictionary");
            raw.resize(length);
            Texture(slot == 212 ? "textures/txd/menu.txd" : "textures/txd/fonts.txd", std::move(raw));
        }
    }

    void CLcsMediaConverter::Wheels()
    {
        const auto game = m_Disc.GameData();
        const auto count = Word(game, 56), table = Word(game, 60);
        std::set<u32> wheels;
        for (u32 id = 0; id < count; ++id)
        {
            const auto p = Word(game, table + 4 * id);
            if (p && (Word(game, p + 16) & 255) == 6 && Word(game, p + 56) == 0)
                wheels.insert(Word(game, p + 64) & 65535);
        }
        for (const auto id : wheels)
        {
            m_Poll();
            Require(id < count, "Invalid resident wheel index");
            const auto model = Word(game, table + 4 * id);
            Require(model && (Word(game, model + 16) & 255) == 1 && (Word(game, model + 52) & 255),
                    "Invalid wheel definition");
            const auto atomic = Word(game, Word(game, model + 36)), geometry = Word(game, atomic + 20);
            const auto materials = Word(game, geometry + 12), n = Word(game, geometry + 16);
            Require(n && n <= 128 && (Word(game, atomic) & 255) == 1, "Invalid LCS wheel geometry");
            // Adapt an isolated copy of the resident image to the one-atomic RSL stream layout.
            Bytes chunk(game.begin(), game.end());
            const auto set = [&](u32 at, u32 value)
            {
                Require(at <= chunk.size() - 4, "Bad wheel offset");
                memcpy(chunk.data() + at, &value, 4);
            };
            set(0, 0x6d646c);
            set(28, (Word(game, 28) & 65535) | 0x10000);
            set(32, atomic);
            const auto reloc = Word(game, 16), entries = Word(game, 20);
            Require(reloc + 4ull * entries == game.size(), "Unexpected LCS relocation table");
            bool listed = false;
            for (u32 i = 0; i < entries; ++i)
                listed |= Word(game, reloc + 4 * i) == 32;
            if (!listed)
            {
                Number(chunk, 32);
                set(20, entries + 1);
                set(8, chunk.size());
            }
            for (u32 i = 0; i < n; ++i)
            {
                const auto material = Word(game, materials + 4 * i);
                if (const auto tex = Word(game, material))
                    set(material, tex + 16);
            }
            Write("wheels/" + std::to_string(id) + ".dff", CLcsModelDecoder::Decode(std::move(chunk)));
        }
    }
} // namespace stories::install
