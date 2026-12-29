#pragma once
#include "Installer/IsoReader.h"
#include <span>
#include <map>
#include <charconv>
#include <locale>
namespace stories::install::cuts
{
    // IMG v1 sectors and an external DIR, as used by PC VC's cutscene loader.
    class CArchive
    {
    public:
        Bytes dir, img;
        void Add(const std::string& name, View payload);
    };
    float Number(View src, size_t at);
    Bytes Dat(View src);
    float Half(uint16_t h);
    class CIfpWriter
    {
    public:
        Bytes bytes;
        void Integer(u32 value);
        void Real(float value);
        void Text(const std::string& name);
        size_t Begin(const char* id);
        void End(size_t start);
        void Track(View src, size_t s);
        void Encode(const std::string& block, View src);
    };
    template <class Progress> CArchive Convert(CISOReader& disc, Progress report)
    {
        auto index = disc.Read(disc.Find("PS2/MOCAPPS2.DIR"));
        auto extent = disc.Find("PS2/MOCAPPS2.IMG");
        Require(extent.size == 32413696, "PS2 MOCAP size");
        Bytes bank(extent.size);
        disc.Fetch(extent.at, bank.data(), extent.size);
        Require(Hash256(index) == "d4540bbd737a376618587cc301b8d0a1e08026d8c3934fe121427031931cf58a" &&
                    Hash256(bank) == "df3b99ab27a90f77702d65e0ce0cf3134646d363c0aaadea7e381435dc2bcee1",
                "invalid PS2 MOCAP bank");
        std::map<std::string, View> entries;
        for (size_t p = 0; p < index.size(); p += 32)
        {
            size_t pos = Word(index, p) * 2048ull, size = Word(index, p + 4) * 2048ull;
            Require(pos <= bank.size() && size <= bank.size() - pos, "bad MOCAP extent");
            entries.emplace(NameAt(index, p + 8, 24), View(bank).subspan(pos, size));
        }
        CArchive archive;
        archive.img.reserve(64 * 1024 * 1024);
        for (auto& [file, cut] : entries)
            if (file.ends_with(".CUT"))
            {
                auto key = file.substr(0, file.size() - 4);
                report(key);
                Require(NameAt(cut, 0, 4) == "tuc" && Word(cut, 8) >= 32 && Word(cut, 8) <= cut.size(),
                        "bad PS2 CUT");
                archive.Add(file, AsBytes(NameAt(cut, 32, Word(cut, 8) - 32)));
                archive.Add(key + ".DAT", Dat(entries.at(key + ".CAM")));
                CIfpWriter ifp;
                ifp.Encode(key, entries.at(key + ".ANIM"));
                archive.Add(key + ".IFP", ifp.bytes);
            }
        Require(archive.dir.size() == index.size(), "incomplete MOCAP");
        return archive;
    }
} // namespace stories::install::cuts
