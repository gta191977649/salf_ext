#include "Installer/SoundBank.h"
#include "Installer/Installer.h"

namespace stories::install
{
    std::pair<Bytes, Bytes> ConvertSoundBank(CISOReader& disc)
    {
        // Keep bank zero's original IDs. Append the vehicle sets and record
        // the corresponding PC sample ranges alongside each vehicle.
        tSoundBank table{};
        Bytes pcm(sizeof(table));
        CDigest digest;
        std::map<unsigned, std::pair<unsigned, unsigned>> banks;
        for (unsigned bank = 0; bank <= 35; ++bank)
        {
            if (bank && (bank < 4 || (bank > 25 && bank != 30 && bank != 35)))
                continue;
            const auto stem = "AUDIO/SET" + std::to_string(bank / 10) + "/SFX" + std::to_string(bank) + "_PS.";
            const auto index = disc.Read(disc.Find(stem + "SDT"));
            const auto samples = disc.Read(disc.Find(stem + "RAW"));
            digest.Add(index.data(), index.size());
            digest.Add(samples.data(), samples.size());
            Require(index.size() % 12 == 0 && index.size() / 12 <= std::size(table.entries) - table.count,
                    "invalid PS2 sound directory");
            banks.emplace(bank, std::pair{table.count, unsigned(index.size() / 12)});
            for (size_t i = 0; i < index.size(); i += 12)
            {
                const auto start = Word(index, i), length = Word(index, i + 4), rate = Word(index, i + 8);
                Require(Size(start) + length <= samples.size() && rate && rate <= 65535, "invalid PS2 effect");
                const auto vag = View(samples).subspan(start, length);
                const auto data = DecodeVag(vag, rate);
                i32 loop = -1;
                for (size_t frame = 0; frame < data.size() / 28; ++frame)
                {
                    // SPU ADPCM flag 6 starts the repeating section.
                    if (vag[49 + frame * 16] == 6)
                        loop = i32(frame * 28);
                }
                table.entries[table.count++] = {u32(pcm.size() - sizeof(table)), loop, uint16_t(rate), 0};
                const auto bytes = reinterpret_cast<const u8*>(data.data());
                pcm.insert(pcm.end(), bytes, bytes + data.size() * sizeof(short));
            }
        }
        Require(digest.Finish() == "7092885c3207de43d389f814cbee016bd3770bb64e496e35e77ae4ee01f6e223",
                "incorrect US vehicle or weapon sound bank");
        memcpy(pcm.data(), &table, sizeof(table));

        const auto game = disc.GameData();
        const auto exe = disc.Read(disc.Find("SLUS_215.90"));
        std::ostringstream out;
        for (unsigned id = 170; id <= 280; ++id)
        {
            const auto model = Word(game, Word(game, 60) + id * 4);
            Require(model && model <= game.size() - 0x29c && game[model + 16] == 6,
                    "invalid vehicle audio record");
            // g3DTZ CVehicleModelInfo. SLUS 0x1B9244 selects the far
            // sample. The idle lookup at 0x1B920C uses the near bank.
            const auto rev = Word(game, model + 0x284), nearBank = Word(game, model + 0x288);
            const auto [first, count] = banks.at(nearBank);
            const auto idle =
                nearBank >= 4 && nearBank <= 25 ? Word(exe, 0x4a9538 - 0xff000 + 8 * (nearBank - 4)) : 0;
            Require(rev < 292 && idle < 292 && first >= 292 && first + count <= table.count,
                    "invalid vehicle engine samples");
            out << id << ' ' << rev << ' ' << idle << ' ' << nearBank << ' ' << first << ' ' << count;
            for (unsigned offset : {0x28c, 0x290, 0x294, 0x298})
                out << ' ' << Word(game, model + offset);
            out << '\n';
        }
        return {std::move(pcm), AsBytes(out.str())};
    }

    void InstallSoundBank(CGameInstaller& installer)
    {
        const auto [bank, settings] = ConvertSoundBank(installer.Source());
        installer.Put(EffectsBank, bank);
        installer.Put(VehicleAudio, settings);
    }
} // namespace stories::install
