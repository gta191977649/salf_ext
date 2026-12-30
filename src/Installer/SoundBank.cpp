#include "Installer/SoundBank.h"
#include <cctype>
#include "Audio/Adpcm.h"
#include "Installer/Installer.h"

namespace stories::install
{
    Bytes ConvertLcsSoundBanks(CISOReader& disc, CGameInstaller* destination)
    {
        std::ostringstream manifest, slots;
        auto emit = [&](const std::string& path, const Bytes& data)
        {
            manifest << "pcm " << Hash256(data) << ' ' << data.size() << ' ' << path << '\n';
            if (destination)
                destination->Put(path, data);
        };
        slots << "bank\tsample\tfile\tentry\n";
        unsigned converted = 0, unresolved = 0, speechBase = 0;
        for (unsigned bank = 0; bank < 67; ++bank)
        {
            const auto stem = "AUDIO/SET" + std::to_string(bank / 10) + "/SFX" + std::to_string(bank) + "_PS.";
            const auto index = disc.Read(disc.Find(stem + "SDT"));
            const auto data = disc.Find(stem + "RAW");
            Bytes vag;
            Require(index.size() % 12 == 0, "Invalid LCS SDT length");
            if (bank < 2)
                speechBase += unsigned(index.size() / 12);
            // Bank 2 alone contains more than 5,000 speech entries. Each SA bank holds 400.
            tSoundBank table{};
            Bytes pcm(sizeof(table));
            unsigned part = 0;
            auto filename = [&] { return "audio/sfx/lcs" + std::to_string(bank) + "_" + std::to_string(part); };
            auto flush = [&]
            {
                if (!table.count)
                    return;
                memcpy(pcm.data(), &table, sizeof(table));
                emit(filename(), pcm);
                table = {};
                pcm.resize(sizeof(table));
                ++part;
            };
            for (u32 i = 0; i < index.size(); i += 12)
            {
                if (destination && i % (64 * 12) == 0)
                    destination->Report("Decoding LCS sound bank " + std::to_string(bank));
                auto offset = Word(index, i), length = Word(index, i + 4), rate = Word(index, i + 8);
                Require(length && length <= 1024 * 1024 && Size(offset) + length <= data.size,
                        "Invalid LCS sound range");
                vag.resize(length);
                disc.Fetch(data.at + offset, vag.data(), length);
                if (NameAt(vag, 0, 4) != "VAGp")
                {
                    // Headerless PS2 samples have no reliable rate. Keep their original SDT and RAW.
                    ++unresolved;
                    continue;
                }
                Require(rate && rate <= 65535, "Invalid LCS sound rate");
                const auto samples = DecodeVag(vag, rate);
                i32 loop = -1;
                for (size_t frame = 0; frame < samples.size() / 28; ++frame)
                    if (vag[49 + frame * 16] == 6)
                        loop = i32(frame * 28);
                slots << bank << '\t' << i / 12 << '\t' << filename() << '\t' << table.count << '\n';
                table.entries[table.count++] = {u32(pcm.size() - sizeof(table)), loop, uint16_t(rate), 0};
                const auto bytes = reinterpret_cast<const u8*>(samples.data());
                pcm.insert(pcm.end(), bytes, bytes + samples.size() * sizeof(short));
                ++converted;
                if (table.count == std::size(table.entries))
                    flush();
            }
            flush();
        }
        Require(converted == 5632 && unresolved == 29, "Unexpected LCS sound inventory");
        emit("audio/sfx/pcm.tsv", AsBytes(slots.str()));
        // SLUS-21423 names are script keys, not the often different VAG recording labels.
        // Preserve source order, including aliases and repeated keys.
        const auto boot = disc.Read(disc.Find("SLUS_214.23"));
        std::ostringstream speech;
        const auto loadBias = Word(boot, 60) - Word(boot, 56);
        for (u32 row = 0x28F418; row < 0x292E68; row += 8)
        {
            auto key = NameAt(boot, Word(boot, row) - loadBias, 8);
            for (char& ch : key)
                ch = char(std::toupper(static_cast<unsigned char>(ch)));
            const auto id = Word(boot, row + 4);
            Require(!key.empty() && id >= speechBase, "Invalid LCS speech key");
            speech << key << '\t' << id - speechBase << '\n';
        }
        emit("audio/sfx/speech.tsv", AsBytes(speech.str()));
        return AsBytes(manifest.str());
    }

    Bytes ConvertVehicleAudioTuning(CISOReader& disc, bool lcs)
    {
        const auto exe = disc.Read(disc.Find(lcs ? "SLUS_214.23" : "SLUS_215.90"));
        Require(Hash256(exe) == (lcs ? "65bc2ec3d8a1b9f8482fb7e69427f2539e7e7b49d9dd262bf31aa8aa54ec53b2"
                                     : "3b43be57d60a29df35e41504d67bbf728d5ce2fc5aab6bbf928cbbc5963fe547"),
                "Unsupported Stories engine audio executable");
        // Signed pitch offsets are stored in file order. Base frequencies are
        // immediate operands in the player engine routine (US ELF virtual addresses).
        const auto immediate = [&](unsigned address) { return Word(exe, address - 0xff000) & 65535; };
        std::ostringstream out;
        out << (lcs ? "SLUS-21423" : "SLUS-21590") << " 1\n";
        for (unsigned i = 0; i < 6; ++i)
            out << int32_t(Word(exe, (lcs ? 0x292e70 : 0x387598) + 4 * i)) << (i == 5 ? '\n' : ' ');
        out << immediate(lcs ? 0x1a2808 : 0x1ba190) << ' ' << immediate(lcs ? 0x1a2a70 : 0x1ba458) << ' '
            << immediate(lcs ? 0x1a2ae8 : 0x1ba4cc) << ' ' << immediate(lcs ? 0x1a2584 : 0x1b9ed8) << '\n';
        return AsBytes(out.str());
    }

    Bytes ConvertDoorProfiles(CISOReader& disc, bool lcs)
    {
        const Bytes executable = lcs ? disc.Read(disc.Find("SLUS_214.23")) : Bytes{};
        const View data = lcs ? View(executable) : disc.GameData();
        if (lcs)
            Require(Hash256(executable) == "65bc2ec3d8a1b9f8482fb7e69427f2539e7e7b49d9dd262bf31aa8aa54ec53b2",
                    "Unexpected LCS vehicle sound table");
        std::ostringstream rows;
        for (unsigned id = lcs ? 130 : 170; id <= (lcs ? 216u : 280u); ++id)
        {
            // The last word in LCS tVehicleSampleData is a byte on VCS CVehicleModelInfo.
            const unsigned kind = lcs ? Word(data, 0x2b3be0 + (id - 130) * 28 + 24)
                                      : Word(data, Word(data, Word(data, 60) + 4 * id) + 0x29c) & 255;
            Require(kind < 4, "Invalid Stories vehicle door type");
            rows << id << ' ' << kind << '\n';
        }
        return AsBytes(rows.str());
    }

    std::pair<Bytes, Bytes> ConvertLibertyEngines(CISOReader& disc)
    {
        const auto exe = disc.Read(disc.Find("SLUS_214.23"));
        Require(Hash256(exe) == "65bc2ec3d8a1b9f8482fb7e69427f2539e7e7b49d9dd262bf31aa8aa54ec53b2",
                "Unexpected Liberty City Stories audio table");
        tSoundBank table{};
        Bytes pcm(sizeof(table));
        std::map<unsigned, std::pair<unsigned, unsigned>> banks;
        std::map<unsigned, unsigned> indices;
        unsigned base = 0;
        // Keep SDT identities even when a headerless recording has no usable rate.
        for (unsigned bank = 0; bank <= 30; ++bank)
        {
            auto stem = "AUDIO/SET" + std::to_string(bank / 10) + "/SFX" + std::to_string(bank) + "_PS.";
            const auto dir = disc.Read(disc.Find(stem + "SDT"));
            Require(dir.size() % 12 == 0, "Invalid LCS vehicle sound index");
            const unsigned count = unsigned(dir.size() / 12);
            if (!bank || (bank >= 4 && bank <= 23) || bank == 30)
            {
                const auto raw = disc.Read(disc.Find(stem + "RAW"));
                const auto first = table.count;
                for (unsigned i = 0; i < count; ++i)
                {
                    auto offset = Word(dir, i * 12), size = Word(dir, i * 12 + 4), rate = Word(dir, i * 12 + 8);
                    Require(Size(offset) + size <= raw.size() && size >= 48, "Invalid LCS engine recording");
                    const auto vag = View(raw).subspan(offset, size);
                    std::vector<short> samples;
                    const bool header = NameAt(vag, 0, 4) == "VAGp";
                    if (header)
                        samples = DecodeVag(vag, rate);
                    else if ((bank >= 10 && bank <= 14) || bank == 17 || bank == 18)
                    {
                        // Headerless SDT rates contain ADPCM bytes. These engine
                        // events set their own base pitch in LCS audio logic.
                        Require(size % 16 == 0, "Truncated LCS engine ADPCM");
                        rate = bank == 17 ? 14000u : (bank < 15 && i == 2 ? 19000u : 22050u);
                        CADPCMDecoder decoder;
                        for (u32 pos = 0; pos < size && vag[pos + 1] != 7; pos += 16)
                        {
                            const auto start = samples.size();
                            samples.resize(start + 28);
                            decoder.Block(vag.data() + pos, samples.data() + start, 1024, 1);
                            if (vag[pos + 1] & 1)
                                break;
                        }
                    }
                    else
                        continue;
                    Require(!samples.empty() && rate && rate <= 65535 && table.count < std::size(table.entries),
                            "Invalid LCS engine bank");
                    i32 loop = -1;
                    for (size_t frame = 0; frame < samples.size() / 28; ++frame)
                        if (vag[(header ? 49 : 1) + frame * 16] == 6)
                            loop = i32(frame * 28);
                    indices.emplace(base + i, table.count);
                    table.entries[table.count++] = {u32(pcm.size() - sizeof(table)), loop, uint16_t(rate), 0};
                    const auto bytes = reinterpret_cast<const u8*>(samples.data());
                    pcm.insert(pcm.end(), bytes, bytes + samples.size() * sizeof(short));
                }
                if (table.count - first == count)
                    banks.emplace(bank, std::pair{first, count});
            }
            base += count;
        }
        memcpy(pcm.data(), &table, sizeof(table));
        std::ostringstream settings;
        // SLUS-21423 tVehicleSampleData[87] followed by the aligned idle/rev pairs.
        for (unsigned source = 130; source <= 216; ++source)
        {
            const auto p = 0x2b3be0 + (source - 130) * 28;
            const auto rev = Word(exe, p), bank = Word(exe, p + 4);
            const auto idle = bank >= 4 && bank <= 27 ? Word(exe, 0x2b4568 + (bank - 4) * 8) : 0;
            const auto [first, count] = banks[bank];
            settings << source << ' ' << indices.at(rev)
                     << ' ' << (idle ? indices.at(idle) : 0) << ' ' << bank << ' ' << first << ' ' << count;
            for (unsigned offset : {8, 16})
                settings << ' ' << indices.at(Word(exe, p + offset)) << ' ' << Word(exe, p + offset + 4);
            settings << '\n';
        }
        return {std::move(pcm), AsBytes(settings.str())};
    }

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
