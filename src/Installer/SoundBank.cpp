#include "Installer/SoundBank.h"
#include "Installer/ResourceImage.h"
#include <cctype>
#include "Audio/Adpcm.h"
#include "Audio/SoundEffects.h"
#include "Installer/Installer.h"

namespace stories::install
{
    namespace
    {
        struct tVoiceRange
        {
            unsigned first, count;
            const char* prefix;
        };
        // SLUS-21590 0x1C2978 / 0x1625E0 and SLUS-21423 0x1A9238.
        // Default player dispatch, in SFX2_PS.SDT order after removing the
        // preceding two banks (293 / 314). Limit ranges to matching labels.
        constexpr tVoiceRange playerRanges[][2] = {
            {{2223, 28, "MALE_DEATH"}, {2273, 28, "MALE_DEATH"}},
            {{2251, 51, "MALE_PAIN"}, {4483, 16, "IMP_HI"}},
            {{}, {4499, 15, "IMP_LOW"}},
            // VCS event 0x6B uses 0xCCF + [0,19). Its VAG names
            // contain a truncated build path instead of a phrase name.
            {{2986, 19, "C:\\tranfer\\From"}, {4514, 7, "ON_FIRE"}},
            {{}, {4471, 12, "HIT_GROUND"}},
            {{3116, 5, "BUSTEDCALM"}, {4168, 24, "BUSTED"}},
            {{3121, 8, "CHASEDCALM"}, {4192, 20, "CHASED"}},
            {{3129, 9, "CRASHCALM"}, {4212, 31, "CRASH"}},
            {{3138, 8, "FIGHTCALM"}, {4243, 42, "FIGHT"}},
            {{3146, 3, "JACKEDCALM"}, {4285, 23, "JACKED"}},
            {{3149, 8, "JACKINGCALM"}, {4308, 39, "JACKING"}},
            {{3157, 8, "PUCASHCALM"}, {4347, 16, "PICK_UP_CASH"}},
            {{3168, 10, "PULLGUNCALM"}, {4381, 35, "PULL_GUN"}},
            {{3181, 10, "SHOOTCALM"}, {4427, 30, "SHOOT"}},
            // Generic ped ranges store the address of the original ADDIU
            // loading the global first sample. Male death is shared above.
            {{}, {0x1aa2ac, 51, "MALE_PAIN_"}},
            {{0x1c2d94, 21, "MALE_PAIN_ON_FIR"}, {0x1aa2ec, 21, "MALE_PAIN_ON_FIR"}},
            {{0x1c2db4, 23, "MALE_PANIC_"}, {0x1aa30c, 23, "MALE_PANIC_"}},
            {{0x1c2e2c, 34, "FEMALE_PAIN_"}, {0x1aa37c, 34, "FEMALE_PAIN_"}},
            {{0x1c2e4c, 16, "FEMALE_DEATH_"}, {0x1aa39c, 16, "FEMALE_DEATH_"}},
            {{0x1c2e70, 11, "FEMALE_PAIN_ON_F"}, {0x1aa3c0, 11, "FEMALE_PAIN_ON_F"}},
            {{0x1c2e80, 13, "FEMALE_PANIC_"}, {0x1aa3d0, 13, "FEMALE_PANIC_"}}
        };
        static_assert(std::size(playerRanges) == std::tuple_size_v<tPlayerVoices>);
    }

    tPlayerVoices ConvertPlayerVoices(CISOReader& disc, bool liberty)
    {
        const auto index = disc.Read(disc.Find(disc.SoundBank(2) + "SDT"));
        const auto bank = disc.Find(disc.SoundBank(2) + "RAW");
        const auto exe = disc.Read(disc.Find(liberty ? "SLUS_214.23" : "SLUS_215.90"));
        const auto base = (disc.Find(disc.SoundBank(0) + "SDT").size + disc.Find(disc.SoundBank(1) + "SDT").size) / 12;
        tPlayerVoices result;
        for (unsigned i = 0; i < result.size(); ++i)
        {
            auto range = playerRanges[i][liberty];
            if (i >= unsigned(ePlayerVoice::MaleImpact) && range.count)
            {
                const unsigned site = range.first - 0xff000;
                const auto first = Word(exe, site);
                const auto count = Word(exe, site + (i == unsigned(ePlayerVoice::FemaleFire) ? 0x38 : 8));
                Require((first >> 16) == 0x2407 && (first & 0xffff) >= base &&
                            count == (0x24080000u | range.count), "Unexpected PS2 ped voice dispatch");
                range.first = (first & 0xffff) - base;
            }
            Require(index.size() % 12 == 0 && range.first + range.count <= index.size() / 12,
                    "invalid player speech index");
            for (unsigned id = range.first; id < range.first + range.count; ++id)
            {
                const auto offset = Word(index, id * 12), length = Word(index, id * 12 + 4);
                const auto rate = Word(index, id * 12 + 8);
                Require(Size(offset) + length <= bank.size && length >= 48 && length < 1024 * 1024 &&
                            rate && rate <= 65535, "invalid player speech record");
                auto vag = disc.Read({bank.at + offset, length});
                Require(NameAt(vag, 32, 16).starts_with(range.prefix), "wrong player speech bank");
                result[i].push_back({DecodeVag(vag, rate), int(rate), id});
            }
        }
        return result;
    }

    Bytes BuildPlayerVoiceBank(CISOReader& disc, bool liberty)
    {
        Bytes out{'S', 'P', 'V', '3', u8(liberty)};
        for (const auto& group : ConvertPlayerVoices(disc, liberty))
            for (const auto& line : group)
            {
                for (u32 word : {line.record, u32(line.rate), u32(line.pcm.size())})
                    for (int shift = 0; shift < 32; shift += 8)
                        out.push_back(u8(word >> shift));
                const auto pcm = reinterpret_cast<const u8*>(line.pcm.data());
                out.insert(out.end(), pcm, pcm + line.pcm.size() * sizeof(short));
            }
        return out;
    }

    tPlayerVoices ReadPlayerVoiceBank(View data, bool liberty)
    {
        Require(data.size() >= 5 && !memcmp(data.data(), "SPV3", 4) && data[4] == u8(liberty),
                "wrong player speech package");
        tPlayerVoices voices;
        size_t at = 5;
        for (unsigned i = 0; i < voices.size(); ++i)
        {
            const auto& range = playerRanges[i][liberty];
            const auto first = i >= unsigned(ePlayerVoice::MaleImpact) && range.count ? Word(data, at) : range.first;
            Require(first + uint64_t(range.count) <= (liberty ? 5201u : 5526u), "Invalid ped speech range");
            for (unsigned id = first; id < first + range.count; ++id)
            {
                Require(data.size() - at >= 12 && Word(data, at) == id, "bad player speech directory");
                auto& line = voices[i].emplace_back();
                line.record = id;
                line.rate = int(Word(data, at + 4));
                const auto count = Word(data, at + 8);
                at += 12;
                Require(line.rate > 0 && line.rate <= 65535 && count && count <= (data.size() - at) / sizeof(short),
                        "invalid player speech length");
                line.pcm.resize(count);
                memcpy(line.pcm.data(), data.data() + at, count * sizeof(short));
                at += count * sizeof(short);
            }
        }
        Require(at == data.size(), "bad player speech package length");
        return voices;
    }

    static tWeaponReports WeaponReports(CISOReader& disc, View exe, bool liberty)
    {
        // SOUND_WEAPON_SHOT_FIRED: SLUS-21590 0x1BE850, SLUS-21423
        // 0x1A7204. Dispatch by weapon ID minus 18 (VCS) or 16 (LCS).
        const auto index = disc.Read(disc.Find(disc.SoundBank(0) + "SDT"));
        const unsigned dispatch = (liberty ? 0x3aeea0 : 0x4a8430) - 0xff000;
        tWeaponReports weapons{};
        for (unsigned i = 0; i < weapons.size(); ++i)
        {
            if (i == 0 || i == 14 || i == 15 || i == 18)
                continue; // rocket, flamethrower and non-firing case
            const auto pc = Word(exe, dispatch + i * 4) - 0xff000;
            const auto instruction = Word(exe, pc);
            const unsigned left = instruction & 0xffff;
            Require((instruction >> 16) == 0x2402 && (left + 2) * 12 <= index.size(), "Bad weapon dispatch");
            unsigned rate = Word(index, left * 12 + 8), spread = 0;
            if (i == 6 || i == 8 || i == 10)
            {
                // TEC and Ruger each serve two actions at different pitches.
                const auto base = pc + (liberty ? 0 : 4);
                spread = Word(exe, base + 0x10) & 0xffff;
                rate = Word(exe, base + (i == 6 ? 0x48 : 0x40)) & 0xffff;
            }
            else if (i == 12 || i == 13)
                rate = Word(exe, pc + ((i == 12) == liberty ? 0x34 : 0x38)) & 0xffff;
            Require(rate && rate <= 65535 && spread < rate, "Invalid weapon pitch");
            weapons[i] = {uint16_t(left - (liberty && left > 22)), uint16_t(rate),
                          uint16_t(spread ? spread : rate >> 5)};
        }
        return weapons;
    }

    Bytes ConvertSurfaceBank(CISOReader& disc, bool liberty)
    {
        // Both US discs keep the front end and material footsteps outside
        // SFX0. Keep the engine and mission bank indices stable on upgrade.
        tSoundBank table{};
        // SLUS-21423 0x2B3EA8 / SLUS-21590 0x312070 read one word per
        // material. Their continuous scrape handlers load immediate IDs.
        const auto exe = disc.Read(disc.Find(liberty ? "SLUS_214.23" : "SLUS_215.90"));
        tCollisionSounds collision{};
        const auto sample = [liberty](unsigned index)
        {
            Require(index < (liberty ? 313u : 292u) && !(liberty && index == 22), "Bad PS2 collision sample");
            return uint16_t(index);
        };
        for (unsigned i = 0; i < collision.impacts.size(); ++i)
            collision.impacts[i] = sample(Word(exe, (liberty ? 0x3bc780 : 0x4b57c0) - 0xff000 + 4 * i));
        constexpr unsigned sites[][4] = {{0x3125e8, 0x312704, 0x312778, 0x312664},
                                         {0x2b44e0, 0x2b45f8, 0x2b466c, 0x2b455c}};
        for (unsigned i = 0; i < collision.loops.size(); ++i)
        {
            const auto instruction = Word(exe, sites[liberty][i] - 0xff000);
            Require((instruction >> 16) == 0x2402, "Unexpected PS2 collision dispatch");
            collision.loops[i] = sample(instruction & 0xffff);
        }
        const auto weapons = WeaponReports(disc, exe, liberty);
        Bytes pcm(sizeof(table) + sizeof(collision) + sizeof(weapons));
        memcpy(pcm.data() + sizeof(table), &collision, sizeof(collision));
        memcpy(pcm.data() + sizeof(table) + sizeof(collision), &weapons, sizeof(weapons));
        for (unsigned bank : {3u, 61u, 62u, 63u, 64u, 65u, 66u})
        {
            const auto& stem = disc.SoundBank(bank);
            const auto index = disc.Read(disc.Find(stem + "SDT"));
            const auto data = disc.Find(stem + "RAW");
            const unsigned count = bank == 3 ? 8 : bank >= 65 || (bank == 61 && !liberty) ? 4 : 5;
            Require(index.size() == count * 12, "Unexpected Stories surface bank size");
            for (unsigned i = 0; i < count; ++i)
            {
                const auto offset = Word(index, i * 12), length = Word(index, i * 12 + 4);
                const auto rate = Word(index, i * 12 + 8);
                Require(Size(offset) + length <= data.size && length >= 48 && length <= 1024 * 1024 &&
                            rate && rate <= 65535, "Invalid Stories surface sound");
                const auto vag = disc.Read({data.at + offset, length});
                Require(NameAt(vag, 32, 16).starts_with(bank == 3 ? "SFX_FE_" : "SFX_FOOTSTEP_"),
                        "Unexpected Stories surface sound");
                const auto samples = DecodeVag(vag, rate);
                table.entries[table.count++] = {u32(pcm.size() - sizeof(table)), -1, uint16_t(rate), 0};
                const auto bytes = reinterpret_cast<const u8*>(samples.data());
                pcm.insert(pcm.end(), bytes, bytes + samples.size() * sizeof(short));
            }
        }
        memcpy(pcm.data(), &table, sizeof(table));
        return pcm;
    }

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
            const auto& stem = disc.SoundBank(bank);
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

    static Bytes AudioExecutable(CISOReader& disc, bool lcs)
    {
        const auto exe = disc.Read(disc.Find(lcs ? "SLUS_214.23" : "SLUS_215.90"));
        Require(Hash256(exe) == (lcs ? "65bc2ec3d8a1b9f8482fb7e69427f2539e7e7b49d9dd262bf31aa8aa54ec53b2"
                                     : "3b43be57d60a29df35e41504d67bbf728d5ce2fc5aab6bbf928cbbc5963fe547"),
                "Unsupported Stories engine audio executable");
        return exe;
    }

    Bytes ConvertVehicleAudioTuning(CISOReader& disc, bool lcs)
    {
        const auto exe = AudioExecutable(disc, lcs);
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

    Bytes ConvertRadioProfiles(CISOReader& disc, bool lcs)
    {
        // CPedModelInfo preferences read by SLUS-21590 0x212F04 and
        // SLUS-21423 0x1F0024. Keep both entries, including Radio Off.
        const auto game = disc.GameData();
        const CResourceImage image(game);
        const unsigned count = lcs ? 120 : 170, offset = lcs ? 0x40 : 0x44;
        const auto models = image.Root(7, (lcs ? count : 281) * 4);
        const u8 off = lcs ? 10 : 9;
        Bytes result(count * 2, off);
        for (unsigned id = 0; id < count; ++id)
        {
            const auto field = models + id * 4;
            if (!Word(game, field))
                continue;
            const auto ped = image.Resolve(field, offset + 2);
            for (unsigned i = 0; i < 2; ++i)
            {
                const auto station = game[ped + offset + i];
                Require(station <= off, "Invalid driver radio preference");
                result[id * 2 + i] = station;
            }
        }
        // US vehicle constructors, receiver tests and dispatch checks encode
        // model comparisons in the executable. Read their operands after
        // verifying the build, just like the engine audio tuning above.
        const auto exe = AudioExecutable(disc, lcs);
        const auto immediate = [&](unsigned pc) { return Word(exe, pc - 0xff000) & 0xffffu; };
        for (const unsigned pc : {lcs ? 0x1efff4u : 0x212ef4u, lcs ? 0x1efffcu : 0x212efcu})
        {
            const auto id = immediate(pc);
            Require(id < count, "Invalid favourite station driver");
            result[id * 2] = FavouriteRadio;
        }
        const unsigned first = lcs ? 130 : 170, limit = lcs ? 217 : 281;
        Bytes receivers(limit, RandomRadio);
        const auto set = [&](unsigned pc, u8 value)
        {
            const auto id = immediate(pc);
            Require(id >= first && id < limit, "Invalid radio model");
            receivers[id] = value;
        };
        const auto range = [&](unsigned low, unsigned high, u8 value)
        {
            const auto begin = immediate(low), end = immediate(high);
            Require(first <= begin && begin < end && end <= limit, "Invalid radio model range");
            std::fill(receivers.begin() + begin, receivers.begin() + end, value);
        };
        const auto station = immediate(lcs ? 0x327710 : 0x3f384c);
        Require(station < off && immediate(lcs ? 0x32771c : 0x3f3858) == off, "Unexpected Stories dial");
        if (lcs)
        {
            set(0x327678, station);
            range(0x3276ac, 0x3276a4, station);
            set(0x3276d4, station);
            set(0x327688, off);
            set(0x327690, off);
            range(0x327670, 0x327660, off);
            for (unsigned pc : {0x16a0d4, 0x16a0e0, 0x16a2ac, 0x16a2dc})
                set(pc, RestrictedRadio);
            range(0x16a2a4, 0x16a29c, RestrictedRadio);
            range(0x16a2c8, 0x16a2c0, RestrictedRadio);
        }
        else
        {
            range(0x3f381c, 0x3f3814, station);
            set(0x3f3840, station);
            set(0x3f382c, off);
            // The signed CVehicleModelInfo override wins over the constructor.
            for (unsigned id = first; id < limit; ++id)
            {
                const auto model = image.Resolve(models + id * 4, 0x29e);
                const u8 preset = game[model + 0x29d];
                if (preset == RandomRadio)
                    continue;
                Require(preset <= off, "Invalid default radio station");
                receivers[id] = preset;
            }
            range(0x18b7d0, 0x18b7c8, RestrictedRadio);
            range(0x18ba2c, 0x18ba24, RestrictedRadio);
            for (unsigned pc : {0x18b7b4, 0x18b7e4, 0x18ba14, 0x18ba3c, 0x18ba50, 0x18ba64, 0x18ba74,
                                0x18ba7c, 0x18ba90, 0x18ba98})
                set(pc, RestrictedRadio);
        }
        result.insert(result.end(), receivers.begin(), receivers.end());
        return result;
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
            const auto& stem = disc.SoundBank(bank);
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
            const auto& stem = disc.SoundBank(bank);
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
