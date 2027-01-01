#include "Installer/SpeechBank.h"
#include "Installer/SoundBank.h"
namespace stories::install
{
    std::string SpeechName(const std::string& key)
    {
        return std::string(speechDir) + key + ".wav";
    }

    bool SpeechKey(std::string_view key)
    {
        return !key.empty() && key.size() <= 8 &&
               key.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") == key.npos;
    }

    u32 SoundId(std::string_view key)
    {
        u32 v = ~0u;
        for (auto ch : key)
        {
            v ^= u8(ch);
            for (int i = 0; i < 8; i++)
                v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0);
        }
        return v;
    }

    std::set<std::string> SpeechKeys(View scm, View lookup, int mission)
    {
        auto code = scm.subspan(8);
        auto table = Word(code, Word(code, 3) + 3), count = Word(code, table + 16);
        Require(mission >= -1 && mission < int(count) && lookup.size() % 4 == 0, "invalid speech directory");
        auto first = mission < 0 ? 0u : Word(code, table + 20 + mission * 4);
        auto last = u32(mission + 1) < count ? Word(code, table + 24 + mission * 4) : code.size();
        Require(first < last && last <= code.size(), "invalid speech segment");
        std::set<std::string> keys;
        // Intersect typed SCM labels with names known to the PS2 audio directory.
        // No script rewriting, sequence or speaker selection takes place here.
        for (size_t p = first; p < last; p++)
            if (code[p] == 10)
            {
                auto name = NameAt(code, p + 1, std::min<size_t>(9, last - p - 1));
                if (!SpeechKey(name) || p + 1 + name.size() >= last || code[p + 1 + name.size()])
                    continue;
                auto crc = SoundId(name);
                for (size_t i = 0; i < lookup.size(); i += 4)
                    if (Word(lookup, i) == crc)
                    {
                        keys.insert(name);
                        break;
                    }
            }
        return keys;
    }

    Bytes PcmWave(const std::vector<short>& pcm, u32 rate, u32 channels)
    {
        Require(!pcm.empty() && pcm.size() < 10000000 && rate >= 6400 && rate <= 48000, "invalid decoded speech");
        u32 size = pcm.size() * 2;
        Bytes bytes;
        bytes.reserve(44 + size);
        Append(bytes, AsBytes("RIFF"));
        Number(bytes, 36 + size);
        Append(bytes, AsBytes("WAVEfmt "));
        Number(bytes, 16);
        Number(bytes, 1, 2);
        Number(bytes, channels, 2);
        Number(bytes, rate);
        Number(bytes, rate * channels * 2);
        Number(bytes, channels * 2, 2);
        Number(bytes, 16, 2);
        Append(bytes, AsBytes("data"));
        Number(bytes, size);
        Append(bytes, View(reinterpret_cast<const u8*>(pcm.data()), size));
        return bytes;
    }

    Bytes CutDialogue(CISOReader& disc, const tSceneStream& stream, const std::function<void()>& poll)
    {
        auto ext = disc.Find(stream.member);
        Require(ext.size == stream.size && ext.size % 16384 == 0, "invalid cutscene stream extent");
        auto data = disc.Read(ext);
        Require(Hash256(data) == stream.hash, std::string("invalid cutscene audio ") + stream.scene);
        return PcmWave(DecodeStereoStream(data, poll), 32000, 2);
    }
    std::vector<short> DecodeStereoStream(View data, const std::function<void()>& poll)
    {
        Require(!data.empty() && data.size() % 16384 == 0, "invalid stereo stream extent");
        std::vector<short> pcm(data.size() / 16 * 28);
        CADPCMDecoder hist[2];
        for (size_t p = 0; p < data.size(); p += 16384)
        {
            if (poll)
                poll();
            for (int side = 0; side < 2; side++)
                for (size_t i = 0; i < 8192; i += 16)
                    hist[side].Block(data.data() + p + side * 8192 + i, pcm.data() + (p + 2 * i) / 16 * 28 + side,
                                     1024);
        }
        return pcm;
    }

    CSpeechBank::CSpeechBank(CISOReader& iso)
        : m_Disc(iso), m_Names(m_Disc.Read(m_Disc.Find("AUDIO/M_LOOKUP.BIN"))),
          m_Index(m_Disc.Read(m_Disc.Find(m_Disc.SoundBank(67) + "SDT"))),
          m_Bank(m_Disc.Find(m_Disc.SoundBank(67) + "RAW"))
    {
        Require(m_Index.size() == m_Names.size() * 3 && m_Bank.size == 27947264 &&
                    Hash256(m_Names) == "834b9704a30927c80e7555025f83c345145b527756cba76d400b57042fea0a31" &&
                    Hash256(m_Index) == "d173f397f0c37286cf1ef7677e9c8e750b2ea0b47b60d5ff0c0b611bec705720",
                "incorrect speech bank");
    }

    std::vector<short> DecodeVag(View vag, u32 rate)
    {
        const auto len = vag.size();
        Require(len > 48 && len % 16 == 0, "invalid VAG size");
        auto be = [&](size_t p) { return __builtin_bswap32(Word(vag, p)); };
        Require(NameAt(vag, 0, 4) == "VAGp" && be(12) == len - 48 && be(16) == rate, "invalid VAG header");
        CADPCMDecoder history;
        std::vector<short> pcm;
        for (u32 p = 48; p < len && vag[p + 1] != 7; p += 16)
        {
            auto n = pcm.size();
            pcm.resize(n + 28);
            history.Block(vag.data() + p, pcm.data() + n, 1024, 1);
            if (vag[p + 1] & 1)
                break;
        }
        Require(!pcm.empty(), "empty VAG");
        return pcm;
    }

    std::map<std::string, Bytes> FrontendSounds(CISOReader& disc)
    {
        auto baseIndex = disc.Read(disc.Find(disc.SoundBank(0) + "SDT"));
        auto baseBank = disc.Read(disc.Find(disc.SoundBank(0) + "RAW"));
        Require(Hash256(baseIndex) == "587488483f2ad2792184f8a1ea0287f4e6e545e54e55502225476b70bee68041" &&
                    Hash256(baseBank) == "bb5f1e41e7238ca66870190e9535d79bd940a84f7fcbcb8d9703a4a070b0c135",
                "incorrect US frontend sound bank");
        // Event 0xC5 at SLUS 0x1C57B8 selects global sample 0x16BE.
        // Banks 0-2 have 292, 1 and 5526 entries, so it is bank 3 entry 3.
        auto menuIndex = disc.Read(disc.Find(disc.SoundBank(3) + "SDT"));
        auto menuBank = disc.Read(disc.Find(disc.SoundBank(3) + "RAW"));
        Require(Hash256(menuIndex) == "7fd67040da28d51057fdac31e228d9fbc55d0856864144f1a4d834ec98841a6d" &&
                    Hash256(menuBank) == "624a2d1f4d0eb80913c44fe14bd796351a1f2a1a729c170c6c7191f3ff6632e1",
                "incorrect US menu sound bank");
        std::map<std::string, Bytes> result;
        for (auto sample : frontendSamples)
        {
            Require(sample.bank == 0 || sample.bank == 3, "unknown frontend sound bank");
            const auto& index = sample.bank == 3 ? menuIndex : baseIndex;
            const auto& bank = sample.bank == 3 ? menuBank : baseBank;
            const u32 rate = Word(index, sample.index * 12 + 8);
            auto channel = [&](unsigned id)
            {
                const auto pos = Word(index, id * 12), len = Word(index, id * 12 + 4);
                Require(Word(index, id * 12 + 8) == rate && Size(pos) + len <= bank.size(), "invalid SFX record");
                return DecodeVag(View(bank).subspan(pos, len), rate);
            };
            if (!sample.stereo)
            {
                // The script-object mixer sets a fixed speed for the gate voices.
                const auto playback = sample.index == 163 || sample.index == 164 ? 0x4ebfu : rate;
                result[sample.name] = PcmWave(channel(sample.index), playback, 1);
                continue;
            }
            // SLUS 001C5A84..001C5B08 emits L, R and a separate centred voice.
            auto left = channel(sample.index), right = channel(sample.index + 1),
                 centre = channel(sample.index - 1);
            // Event 0x3F overrides only the side voices to 5382 Hz (001C58DC).
            if (std::string_view(sample.name) == "weaponlow")
            {
                auto pitch = [rate](const std::vector<short>& source)
                {
                    std::vector<short> out(source.size() * rate / 5382);
                    for (size_t i = 0; i < out.size(); ++i)
                        out[i] = source[i * 5382 / rate];
                    return out;
                };
                left = pitch(left);
                right = pitch(right);
            }
            std::vector<short> pcm(2 * std::max({left.size(), right.size(), centre.size()}));
            for (size_t i = 0; i < pcm.size() / 2; ++i)
            {
                const int mid = i < centre.size() ? centre[i] : 0;
                pcm[i * 2] = short((mid + (i < left.size() ? left[i] : 0)) / 2);
                pcm[i * 2 + 1] = short((mid + (i < right.size() ? right[i] : 0)) / 2);
            }
            result[sample.name] = PcmWave(pcm, rate, 2);
        }
        return result;
    }

    Bytes CSpeechBank::MissionLookup()
    {
        // SLUS-21590 0x1C66A4 retries a failed lookup with the key at 0x4A94A0.
        // Store the fallback from the same executable as the bank, not a script alias.
        const auto exe = m_Disc.Read(m_Disc.Find("SLUS_215.90"));
        Require(Hash256(exe) == exeHash && Word(exe, 0xC76A4) == 0x3C02004B && Word(exe, 0xC76A8) == 0x245094A0,
                "invalid PS2 mission audio resolver");
        const auto fallback = NameAt(exe, 0x3AA4A0, 8);
        Require(SpeechKey(fallback), "invalid PS2 mission audio default");
        Bytes lookup = AsBytes(fallback);
        lookup.resize(8);
        Append(lookup, m_Names);
        return lookup;
    }

    Bytes CSpeechBank::ReadCommand(const std::string& key)
    {
        auto id = SoundId(key);
        size_t pos = 0;
        while (pos < m_Names.size() && Word(m_Names, pos) != id)
            pos += 4;
        Require(pos < m_Names.size(), "missing voice " + key);
        u32 offset = Word(m_Index, pos * 3), len = Word(m_Index, pos * 3 + 4), rate = Word(m_Index, pos * 3 + 8);
        Require(len > 48 && len <= 2 * 1024 * 1024 && len % 16 == 0 && Size(offset) + len <= m_Bank.size,
                "invalid speech extent");
        auto vag = m_Disc.Read({m_Bank.at + offset, len});
        return PcmWave(DecodeVag(vag, rate), rate, 1);
    }
} // namespace stories::install
