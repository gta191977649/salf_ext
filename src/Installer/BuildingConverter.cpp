#include "Installer/BuildingConverter.h"
extern "C"
{
#include "../../vendor/puff/puff.h"
}

namespace stories::install
{
    Bytes ExtractEmpireModels(CISOReader& disc)
    {
        // SLUS-21590 0x2E3638 loads six names per business, starting with
        // type one. 0x2E4EAC selects the damaged bank after the three scales.
        const auto elf = disc.Read(disc.Find("SLUS_215.90"));
        const auto game = disc.GameData();
        const auto table = Word(game, 0x3C), count = Word(game, 0x38);
        Require(count == 7941, "invalid model directory");
        std::map<uint32_t, unsigned> models;
        for (unsigned i = 0; i < count; ++i)
            if (const auto model = Word(game, table + 4 * i))
                models.emplace(Word(game, model + 8), i);
        std::ostringstream out;
        for (unsigned i = 6; i < 42; ++i)
        {
            const auto address = Word(elf, 0x488068 - 0xFF000 + 4 * i);
            Require(address >= 0xFF000 && address - 0xFF000 + 24ULL <= elf.size(), "invalid empire model name");
            const auto name = NameAt(elf, address - 0xFF000, 24);
            Require(name.starts_with("eb_"), "invalid empire model");
            uint32_t key = 0xffffffff;
            for (unsigned char c : name)
            {
                key ^= std::toupper(c);
                for (int bit = 0; bit < 8; ++bit)
                    key = (key >> 1) ^ ((key & 1) ? 0xedb88320u : 0u);
            }
            Require(models.contains(key), "unresolved empire model");
            const auto model = models.at(key);
            const int group = int16_t(Word(game, Word(game, table + model * 4) + 32));
            Require(group >= 0 && group < 63, "invalid empire point group");
            out << i / 6 << ' ' << i % 3 + 1 << ' ' << (i % 6 >= 3) << ' ' << model << ' ' << group << '\n';
        }
        return AsBytes(out.str());
    }

    Bytes ExtractBuildingData(CISOReader& disc)
    {
        // Both US island LVZ files contain the same 180 swap bindings, in
        // entity order. Keep the first binding even when the scenery has
        // other layers sharing the same key and state.
        const auto raw = disc.Read(disc.Find("MAINLA.LVZ"));
        Require(Hash256(raw) == "6c7bab7a12d0b61ddd9c527ba5b4a6cf5f0e89593edda2fcf02a693a805e1e6e",
                "invalid building table source");
        Bytes level(5567320);
        unsigned long size = level.size(), input = raw.size() - 6;
        Require(puff(level.data(), &size, raw.data() + 2, &input) == 0 && size == level.size() &&
                    input == raw.size() - 6 && NameAt(level, 0, 4) == "DLRW" && Word(level, 8) == size &&
                    Word(level, 0x2D0) == 180,
                "invalid island building data");
        const auto game = disc.GameData();
        const auto pool = Word(game, 0x24), models = Word(game, 0x3C), groups = Word(game, 0x94);
        const auto base = Word(game, pool), swaps = Word(level, 0x2D4);
        Require(Word(game, groups) == 63 && Word(game, pool + 8) == 6858, "invalid building metadata");
        auto number = [&](size_t at)
        {
            const auto value = std::bit_cast<float>(Word(game, at));
            Require(std::isfinite(value), "invalid building coordinate");
            return value;
        };
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out.precision(9);
        for (unsigned i = 0; i < 180; ++i)
        {
            const auto p = swaps + i * 28, id = Word(level, p), model = Word(level, p + 16);
            Require(id < 6858 && model < Word(game, 0x38), "bad building slot");
            const auto info = Word(game, models + model * 4);
            Require(info != 0, "missing swap model");
            const auto group = int16_t(Word(game, info + 0x20));
            Require(group >= -1 && group < 63, "invalid building group");
            out << Word(level, p + 4) << ' ' << Word(level, p + 8) << ' ' << id << ' ' << model << ' ' << group;
            const auto matrix = base + id * 96;
            for (unsigned row = 0; row < 4; ++row)
                for (unsigned axis = 0; axis < 3; ++axis)
                    out << ' ' << number(matrix + row * 16 + axis * 4);
            out << '\n';
        }
        unsigned total = 0;
        for (unsigned i = 0; i < 63; ++i)
        {
            const auto count = Word(game, groups + i * 8 + 4), first = Word(game, groups + i * 8 + 8);
            Require(first + 48ULL * count <= game.size(), "invalid building points");
            for (unsigned j = 0; j < count; ++j)
            {
                const auto p = first + 48 * j;
                out << i << ' ' << unsigned(game[p]) << ' ' << unsigned(game[p+1]) << ' ' << unsigned(game[p+2])
                    << ' ' << number(p + 16) << ' ' << number(p + 20) << ' ' << number(p + 24)
                    << ' ' << number(p + 32) << '\n';
                ++total;
            }
        }
        Require(total == 1239, "incomplete building point data");
        return AsBytes(out.str());
    }
} // namespace stories::install
