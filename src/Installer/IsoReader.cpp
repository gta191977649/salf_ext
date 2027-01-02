#include "Installer/IsoReader.h"
#include "Installer/Installer.h"
#include "Scripts/ScriptImage.h"
extern "C"
{
#include "../../vendor/puff/puff.h"
}
namespace stories::install
{
    const std::vector<std::string>& CISOReader::SoundBanks()
    {
        if (!m_SoundBanks.empty())
            return m_SoundBanks;
        // US CDSTREAM.IRX, ten bytes per bank followed by the two ISO9660
        // printf formats. The separate SFX2_%d template is not in this table.
        const auto module = Read(Find("MODULES/CDSTREAM.IRX"));
        const bool liberty = m_Story == eStory::LCS;
        const unsigned first = liberty ? 0x6700 : 0x7a10;
        const unsigned format = liberty ? 0x69a0 : 0x7cb8;
        const auto path = NameAt(module, format, 24);
        Require(path == R"(\AUDIO\SET%s_PS.SDT;1)" &&
                    NameAt(module, format + 24, 24) == R"(\AUDIO\SET%s_PS.RAW;1)",
                "Unsupported CDSTREAM sound directory");
        std::vector<std::string> banks;
        for (unsigned at = first; at + 10 <= format; at += 10)
        {
            const auto name = NameAt(module, at, 10);
            Require(name.size() >= 6 && name[0] >= '0' && name[0] <= '9' &&
                        name.substr(1) == "\\SFX" + std::to_string(banks.size()),
                    "Invalid CDSTREAM bank entry");
            auto stem = path.substr(1, path.size() - 6);
            stem.replace(stem.find("%s"), 2, name);
            std::replace(stem.begin(), stem.end(), '\\', '/');
            banks.push_back(std::move(stem));
        }
        m_SoundBanks = std::move(banks);
        return m_SoundBanks;
    }

    const std::string& CISOReader::SoundBank(unsigned bank)
    {
        return SoundBanks().at(bank);
    }

    View CISOReader::GameData()
    {
        if (!m_GameData.empty())
            return m_GameData;
        const bool lcs = m_Story == eStory::LCS;
        auto compressed = Read(Find(lcs ? "CHK/PS2/GAME.DTZ" : "PS2/GAME.DTZ"));
        const auto digest = lcs ? "a9883c45f9d829c1828f34876fe9b197648466f0155528abaa050700da001f4d"
                                : "570a7504048e8a0187b04b20fec63fc57c404c74b84e7d3ee19df8daab1a365b";
        Require(Hash256(compressed) == digest, "invalid GAME.DTZ");
        Bytes game(lcs ? 6001016 : 6591952);
        unsigned long n = game.size(), in = compressed.size() - 6;
        Require(puff(game.data(), &n, compressed.data() + 2, &in) == 0 && in == compressed.size() - 6 &&
                    n == game.size() && NameAt(game, 0, 4) == "GATG" && Word(game, 8) == n,
                "invalid game data");
        m_GameData = std::move(game);
        return m_GameData;
    }

    u32 Word(View src, size_t at)
    {
        Require(at <= src.size() && src.size() - at >= 4, "truncated record");
        u32 value;
        memcpy(&value, src.data() + at, 4);
        return value;
    }

    std::string NameAt(View src, size_t at, size_t n)
    {
        Require(at <= src.size() && n <= src.size() - at, "truncated name");
        auto p = reinterpret_cast<const char*>(src.data() + at);
        return std::string(p, strnlen(p, n));
    }

    tDiscExtent CISOReader::ReadExtent(View dir, size_t pos)
    {
        return {Size(Word(dir, pos + 2)) * 2048, Word(dir, pos + 10)};
    }

    CISOReader::CISOReader(const fs::path& path) : CISOReader(path, eStory::VCS) {}

    CISOReader::CISOReader(const fs::path& path, eStory story) : m_File(path, std::ios::binary), m_Story(story)
    {
        static_assert(sizeof(std::streamoff) >= 8);
        Require(bool(m_File), "Cannot open ISO");
        m_Length = fs::file_size(path);
        auto header = Read({16 * 2048, 2048});
        Require(NameAt(header, 0, 7) == "\1CD001\1" && header[128] == 0 && header[129] == 8,
                "Expected ISO9660 PS2 disc");
        m_Root = ReadExtent(header, 156);
        auto cnf = Read(Find("SYSTEM.CNF"));
        const auto config = NameAt(cnf, 0, cnf.size());
        std::istringstream lines(config);
        std::string version, boot;
        for (std::string line; std::getline(lines, line);)
        {
            std::istringstream row(line);
            std::string key, equals, value;
            if (!(row >> key >> equals >> value) || equals != "=")
                continue;
            if (key == "VER")
                version = value;
            if (key == "BOOT2")
                boot = value;
        }
        const bool liberty = story == eStory::LCS;
        Require(version == (liberty ? "1.01" : "1.00") &&
                    boot == (liberty ? "cdrom0:\\SLUS_214.23;1" : "cdrom0:\\SLUS_215.90;1"),
                "Unsupported Stories PS2 disc revision");
        if (story == eStory::LCS)
        {
            Require(m_Length == 4010016768ULL, "Expected SLUS-21423 USA");
            Require(Hash256(Read(Find("SLUS_214.23"))) ==
                        "65bc2ec3d8a1b9f8482fb7e69427f2539e7e7b49d9dd262bf31aa8aa54ec53b2",
                    "Unsupported SLUS-21423 version");
            return;
        }
        Require(m_Length == 4149182464ULL, "Expected SLUS-21590 USA");
        Require(Hash256(Read(Find("SLUS_215.90"))) == exeHash, "Unsupported SLUS-21590 version");
    }

    void CISOReader::VerifyImage(std::string_view hash, const std::function<void()>& poll)
    {
        Bytes chunk(2 * 1024 * 1024);
        CDigest digest;
        for (Size offset = 0; offset < m_Length;)
        {
            poll();
            const auto bytes = static_cast<u32>(std::min<Size>(chunk.size(), m_Length - offset));
            Fetch(offset, chunk.data(), bytes);
            digest.Add(chunk.data(), bytes);
            offset += bytes;
        }
        Require(digest.Finish() == hash, "Wrong or damaged Stories disc");
    }

    void CISOReader::Fetch(Size offset, u8* data, u32 bytes)
    {
        Require(offset <= m_Length && bytes <= m_Length - offset, "extent outside disc");
        Require(bool(m_File.seekg(offset).read(reinterpret_cast<char*>(data), bytes)), "ISO read failed");
    }

    Bytes CISOReader::Read(tDiscExtent ext)
    {
        Require(ext.size > 0 && ext.size <= 16 * 1024 * 1024, "oversized ISO metadata");
        Require(ext.at <= m_Length && ext.size <= m_Length - ext.at, "bad ISO extent");
        Bytes data(ext.size);
        Fetch(ext.at, data.data(), ext.size);
        return data;
    }

    tDiscExtent CISOReader::Find(const std::string& path)
    {
        return Locate(path, false);
    }

    std::vector<std::pair<std::string, tDiscExtent>> CISOReader::Members(const std::string& folder)
    {
        const auto dir = Locate(folder, true);
        Require(dir.size && dir.size <= 1024 * 1024, "Invalid ISO directory size");
        const auto block = Read(dir);
        std::vector<std::pair<std::string, tDiscExtent>> files;
        for (size_t p = 0; p < block.size();)
        {
            const auto size = block[p];
            if (!size)
            {
                p = (p / 2048 + 1) * 2048;
                continue;
            }
            Require(size >= 34 && size <= block.size() - p && 33 + block[p + 32] <= size,
                    "Bad ISO directory entry");
            if (!(block[p + 25] & 2))
            {
                auto name = NameAt(block, p + 33, block[p + 32]);
                name = name.substr(0, name.find(';'));
                const auto ext = ReadExtent(block, p);
                Require(!(block[p + 25] & 128) && !name.empty() && name.find("..") == std::string::npos &&
                            name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.") ==
                                std::string::npos &&
                            ext.at <= m_Length && ext.size <= m_Length - ext.at,
                        "Bad ISO member");
                files.emplace_back(name, ext);
            }
            p += size;
        }
        return files;
    }

    tDiscExtent CISOReader::Locate(const std::string& path, bool directory)
    {
        auto ext = m_Root;
        size_t start = 0;
        for (;;)
        {
            auto stop = path.find('/', start);
            auto part = path.substr(start, stop - start);
            auto block = Read(ext);
            bool found = false;
            for (size_t i = 0; i < block.size();)
            {
                unsigned n = block[i];
                if (!n)
                {
                    i = (i / 2048 + 1) * 2048;
                    continue;
                }
                Require(n >= 34 && n <= block.size() - i && 33 + block[i + 32] <= n, "invalid ISO directory");
                auto name = NameAt(block, i + 33, block[i + 32]);
                if (name.substr(0, name.find(';')) == part)
                {
                    Require(bool(block[i + 25] & 2) == (directory || stop != std::string::npos) &&
                                !(block[i + 25] & 128),
                            "unexpected ISO record");
                    ext = ReadExtent(block, i);
                    Require(ext.at <= m_Length && ext.size <= m_Length - ext.at, "bad ISO file range");
                    found = true;
                    break;
                }
                i += n;
            }
            Require(found, "missing disc file: " + path);
            if (stop == std::string::npos)
                return ext;
            start = stop + 1;
        }
    }

    Bytes RawDigest(View data)
    {
        BCRYPT_ALG_HANDLE alg = nullptr;
        BCRYPT_HASH_HANDLE h = nullptr;
        Bytes out(32);
        auto rc = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
        if (!rc)
            rc = BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0);
        if (!rc)
            rc = BCryptHashData(h, const_cast<u8*>(data.data()), data.size(), 0);
        if (!rc)
            rc = BCryptFinishHash(h, out.data(), out.size(), 0);
        if (h)
            BCryptDestroyHash(h);
        if (alg)
            BCryptCloseAlgorithmProvider(alg, 0);
        Require(!rc, "SHA-256 failure");
        return out;
    }

    Bytes MissionDigests(View src, eStory story)
    {
        // Preserve the eight-byte header. Offsets in the table are relative to the payload.
        const auto& profile = GetStoryProfile(story);
        Require(src.size() == profile.size, "truncated SCM");
        auto layout = scm::ReadLayout(src, profile);
        auto code = src.subspan(8);
        Bytes list;
        for (u32 i = 0; i < profile.count; i++)
        {
            auto begin = layout.offsets[i], end = layout.offsets[i + 1];
            auto h = RawDigest(code.subspan(begin, end - begin));
            list.insert(list.end(), h.begin(), h.end());
        }
        Require(Hash256(list) == profile.indexDigest, "mission table mismatch");
        return list;
    }

    Text GxtTable(View src, const std::string& table)
    {
        size_t n = Word(src, 4);
        Require(NameAt(src, 0, 4) == "TABL" && !(n % 12) && n <= src.size() - 8, "GXT directory");
        for (size_t p = 8; p < 8 + n; p += 12)
        {
            if (NameAt(src, p, 8) != table)
                continue;
            size_t k = Word(src, p + 8) + (table == "MAIN" ? 0 : 8);
            Require(NameAt(src, k, 4) == "TKEY", "GXT TKEY");
            size_t size = Word(src, k + 4), t = k + 8 + size;
            Require(!(size % 12) && NameAt(src, t, 4) == "TDAT", "GXT TDAT");
            size_t end = t + 8 + Word(src, t + 4);
            Require(end <= src.size(), "GXT size");
            Text results;
            for (size_t i = k + 8; i < t; i += 12)
            {
                std::string s;
                size_t a = t + 8 + Word(src, i);
                Require(a < end && !(a & 1), "GXT text offset");
                for (; a + 1 < end; a += 2)
                {
                    unsigned c = src[a] + 256 * src[a + 1];
                    if (!c)
                        break;
                    s += char(c < 128 ? c : '?');
                }
                results[NameAt(src, i + 4, 8)] = s;
            }
            return results;
        }
        throw std::runtime_error("Missing text section " + table);
    }

    std::string StationNames(const Text& main)
    {
        std::string result;
        for (unsigned i = 0; i <= 9; i++)
        {
            auto& label = main.at(i == 9 ? "FEA_NON" : "FEA_FM" + std::to_string(i));
            Require(!label.empty() && label.size() < 40, "bad radio label");
            result += label + "\r\n";
        }
        return result;
    }

    void TranslateSubtitle(std::string& text)
    {
        // VCS uses lowercase t to highlight an entrance or destination. SA CFont
        // interprets it as the Triangle sprite. Keep the uppercase PS2 button,
        // the original reset, control and substitution tokens, and SA's palette.
        for (size_t at = 0; (at = text.find('~', at)) != text.npos;)
        {
            const auto end = text.find('~', at + 1);
            if (end == text.npos)
                break;
            if (end == at + 2 && text[at + 1] == 't')
                text[at + 1] = 'y';
            at = end + 1;
        }
    }

    std::string ScriptText(Text main, const Text& extra, std::map<std::string, int>* lengths)
    {
        for (auto& [k, v] : extra)
            main[k] = v;
        if (lengths)
            lengths->clear();
        const Text keys = {{"VEEE", "F / ENTER"},
                           {"VEACC", "W"},
                           {"VEBRK", "S"},
                           {"SWIMD", "W A S D"},
                           {"PEDSPRINT", "SPACE"},
                           {"VECRS", "[ / ]"},
                           {"VEHB", "S"},
                           {"VELL", "Q"},
                           {"VELR", "E"},
                           {"VEWEP", "LMB"},
                           {"VEWEI", "W / S"},
                           {"FLUP", "NUM 8 / DEL"},
                           {"FLDN", "NUM 2 / END"},
                           {"AMMOV", "LEFT / RIGHT"},
                           {"AMBUY", "SPACE"},
                           {"AMEXI", "ENTER"},
                           {"ANS", "TAB"},
                           {"TGSUB", "2 / NUM +"},
                           {"VEHN", "H / CAPS LOCK"},
                           {"VEWEA", "MOUSE"}};
        std::string out;
        for (auto& [k, v] : main)
        {
            // 040F counts the original 16-bit units. GxtTable emits exactly one
            // byte per unit before PC key expansion and whitespace folding.
            if (lengths)
                lengths->emplace(k, int(v.size()));
            if (k.empty() || v.empty() ||
                !std::all_of(k.begin(), k.end(), [](unsigned char c) { return isalnum(c) || c == '_'; }))
                continue;
            size_t p = 0;
            while ((p = v.find("~k~", p)) != std::string::npos)
            {
                auto from = v.find_first_not_of(" \r\t\n", p + 3);
                if (from == std::string::npos || v[from] != '~')
                {
                    p += 3;
                    continue;
                }
                auto to = v.find('~', from + 1);
                if (to == std::string::npos)
                    break;
                auto key = v.substr(from + 1, to - from - 1);
                auto text = keys.contains(key) ? keys.at(key) : key;
                v.replace(p, to - p + 1, text);
                p += text.size();
            }
            std::istringstream words(v);
            std::string token;
            out += k + '\t';
            bool first = true;
            while (words >> token)
            {
                if (!first)
                    out += ' ';
                out += token;
                first = false;
            }
            out += "\r\n";
        }
        return out;
    }

    Bytes AsBytes(const std::string& s)
    {
        return Bytes(s.begin(), s.end());
    }
} // namespace stories::install
