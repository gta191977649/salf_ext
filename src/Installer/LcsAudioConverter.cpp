#include "Installer/LcsAudioConverter.h"
#include <sstream>

namespace stories::install
{
    CLcsAudioConverter::CLcsAudioConverter(CISOReader& disc, CGameInstaller& installer)
        : m_Disc(disc), m_Installer(installer)
    {
    }

    void CLcsAudioConverter::Record(const std::string& name, u32 size, const std::string& digest)
    {
        Require(
            m_Inventory.emplace(name, "audio " + digest + " " + std::to_string(size) + " " + name + "\n").second,
            "Duplicate LCS audio member");
    }

    void CLcsAudioConverter::Write(const std::string& name, const Bytes& bytes)
    {
        m_Installer.Put(name, bytes);
        Record(name, bytes.size(), m_Installer.m_Expected.at(name));
    }

    void CLcsAudioConverter::Copy(const std::string& name, tDiscExtent extent)
    {
        // Stream directly from the ISO into the normal installer transaction. Do not
        // keep an extra copy of the radio streams or the large speech bank in RAM.
        CDigest hash;
        auto& buffer = m_Installer.m_Buffer;
        for (u32 pos = 0; pos < extent.size;)
        {
            m_Installer.Report("Reading LCS audio", pos);
            const u32 n = std::min<u32>(buffer.size(), extent.size - pos);
            m_Disc.Fetch(extent.at + pos, buffer.data(), n);
            hash.Add(buffer.data(), n);
            pos += n;
        }
        const auto digest = hash.Finish();
        m_Installer.Stage(name, extent.size, digest,
                          [&](Size pos, u8* dest, u32 n) { m_Disc.Fetch(extent.at + pos, dest, n); });
        Record(name, extent.size, digest);
    }

    void CLcsAudioConverter::Streams()
    {
        std::ostringstream index;
        index << "group\tname\tsource\tbytes\r\n";
        for (const std::string group : {"MUSIC", "CUTSCENE", "NEWS"})
        {
            for (const auto& [name, extent] : m_Disc.Members("AUDIO/" + group))
            {
                Require(name.ends_with(".VB") && extent.size && extent.size <= 128u * 1024 * 1024 &&
                            !(extent.size % 16),
                        "Invalid LCS stream " + name);
                std::string relative = "audio/" + group + "/" + name;
                for (char& c : relative)
                    if (c >= 'A' && c <= 'Z')
                        c += 'a' - 'A';
                Copy(relative, extent);
                index << group << '\t' << name << '\t' << extent.at << '\t' << extent.size << "\r\n";
            }
        }
        Write("audio/streams.tsv", AsBytes(index.str()));
    }

    void CLcsAudioConverter::Banks()
    {
        std::ostringstream samples;
        samples << "bank\tsample\toffset\tbytes\trate\tencoding\r\n";
        for (unsigned bank = 0; bank < 67; ++bank)
        {
            const auto& stem = m_Disc.SoundBank(bank);
            const auto info = m_Disc.Find(stem + "SDT");
            const auto raw = m_Disc.Find(stem + "RAW");
            Require(info.size && info.size <= 1024 * 1024 && info.size % 12 == 0 && raw.size &&
                        raw.size <= 80u * 1024 * 1024,
                    "Invalid LCS audio bank");
            const auto table = m_Disc.Read(info);
            for (u32 p = 0; p < table.size(); p += 12)
            {
                const auto offset = Word(table, p), size = Word(table, p + 4), rate = Word(table, p + 8);
                Require(size >= 4 && offset <= raw.size && size <= raw.size - offset, "Invalid LCS sample range");
                u8 header[20]{};
                m_Disc.Fetch(raw.at + offset, header, std::min<u32>(size, sizeof(header)));
                samples << bank << '\t' << p / 12 << '\t' << offset << '\t' << size << '\t';
                if (memcmp(header, "VAGp", 4) == 0)
                {
                    Require(size >= 48 && _byteswap_ulong(Word(header, 12)) == size - 48 &&
                                _byteswap_ulong(Word(header, 16)) == rate,
                            "Invalid LCS VAG header");
                    samples << rate << "\tvag\r\n";
                }
                else
                    samples << "\tunresolved\r\n";
            }
            const auto path = "audio/sfx/bank" + std::to_string(bank);
            Copy(path + ".raw", raw);
            Write(path + ".sdt", table);
        }
        Write("audio/samples.tsv", AsBytes(samples.str()));
    }

    std::string CLcsAudioConverter::Convert()
    {
        Streams();
        Banks();
        std::string rows;
        for (const auto& [name, row] : m_Inventory)
            rows += row;
        return rows;
    }
} // namespace stories::install
