#include "Installer/CutsceneConverter.h"
namespace stories::install::cuts
{
    void CArchive::Add(const std::string& name, View payload)
    {
        Require(name.size() < 24 && !payload.empty(), "invalid cutscene entry");
        auto pos = dir.size();
        dir.resize(pos + 32);
        u32 record[] = {u32(img.size() / 2048), u32((payload.size() + 2047) / 2048)};
        memcpy(dir.data() + pos, record, 8);
        memcpy(dir.data() + pos + 8, name.data(), name.size());
        img.insert(img.end(), payload.begin(), payload.end());
        img.resize((img.size() + 2047) / 2048 * 2048);
    }

    float Number(View src, size_t at)
    {
        float x = std::bit_cast<float>(Word(src, at));
        Require(std::isfinite(x), "nonfinite camera");
        return x;
    }

    Bytes Dat(View src)
    {
        Require(NameAt(src, 0, 4) == "MAC", "bad PS2 CAM");
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::fixed << std::setprecision(9);
        int section = 0;
        for (int width : {4, 4, 10, 10})
        {
            size_t p = Word(src, 32 + 4 * section++);
            float n = Number(src, p);
            p += 4;
            Require(n >= 1 && n <= 4096 && int(n) == n, "invalid CAM size");
            out << int(n) << ",\r\n";
            for (int key = 0; key < int(n); key++)
            {
                for (int f = 0; f < width; f++, p += 4)
                    out << Number(src, p) << (f ? "," : "f,");
                out << "\r\n";
            }
            out << ";\r\n";
        }
        out << ";";
        return AsBytes(out.str());
    }

    float Half(uint16_t h)
    {
        int exp = (h >> 10) & 31;
        Require(exp != 31, "nonfinite animation key");
        float v = std::ldexp(float((h & 1023) + (exp ? 1024 : 0)), exp ? exp - 25 : -24);
        return h & 0x8000 ? -v : v;
    }

    void CIfpWriter::Integer(u32 value)
    {
        size_t pos = bytes.size();
        bytes.resize(pos + 4);
        memcpy(bytes.data() + pos, &value, 4);
    }

    void CIfpWriter::Real(float value)
    {
        Integer(std::bit_cast<u32>(value));
    }

    void CIfpWriter::Text(const std::string& name)
    {
        bytes.insert(bytes.end(), name.begin(), name.end());
        bytes.push_back(0);
    }

    size_t CIfpWriter::Begin(const char* id)
    {
        bytes.insert(bytes.end(), id, id + 4);
        Integer(0);
        return bytes.size();
    }

    void CIfpWriter::End(size_t start)
    {
        u32 size = bytes.size() - start;
        memcpy(bytes.data() + start - 4, &size, 4);
        while (bytes.size() % 4)
            bytes.push_back(0);
    }

    void CIfpWriter::Track(View src, size_t s)
    {
        u32 bits = Word(src, s), count = bits >> 16, flags = bits & 65535;
        u32 at = Word(src, s + 4), tag = Word(src, s + 8) & 65535;
        bool moving = (flags & 2) != 0;
        const u32 stride = moving ? 16 : 10;
        Require((flags == 9 || flags == 11) && count && at <= src.size() && count * stride <= src.size() - at,
                "invalid VCS bone track");
        size_t cpan = Begin("CPAN"), anim = Begin("ANIM");
        // Bone IDs, not display names, bind the native VCS skeleton.
        Text(tag == 0 ? "Root" : "BONE_" + std::to_string(tag));
        bytes.resize(anim + 28);
        Integer(count);
        Integer(0);
        Integer(0);
        Integer(tag);
        End(anim);
        auto keys = Begin(moving ? "KRT0" : "KR00");
        double time = 0;
        for (unsigned i = 0; i < count; i++, at += stride)
        {
            uint16_t h[8]{};
            memcpy(h, src.data() + at, stride);
            // ANPK stores conjugate rotations and absolute key times.
            for (int j = 0; j < 3; j++)
                Real(-Half(h[j]));
            Real(Half(h[3]));
            if (moving)
                for (int j = 5; j < 8; j++)
                    Real(Half(h[j]));
            time += Half(h[4]);
            Real(float(time));
        }
        End(keys);
        End(cpan);
    }

    void CIfpWriter::Encode(const std::string& block, View src)
    {
        Require(NameAt(src, 0, 4) == "mina", "bad PS2 ANIM");
        size_t reloc = Word(src, 12);
        std::set<u32> fields;
        for (unsigned i = 0; i < Word(src, 20); i++)
            fields.insert(Word(src, reloc + 4 * i));
        unsigned clips = 0;
        while (fields.contains(32 + 4 * clips))
            ++clips;
        Require(clips && clips <= 256, "invalid clip count");
        auto anpk = Begin("ANPK"), info = Begin("INFO");
        Integer(clips);
        Text(block);
        End(info);
        for (unsigned i = 0; i < clips; i++)
        {
            auto header = Word(src, 32 + 4 * i), seq = Word(src, header);
            auto label = NameAt(src, header + 4, 24);
            unsigned slots = Word(src, header + 28) & 65535;
            Require(slots && slots <= 256 && !label.empty(), "bad motion header");
            auto name = Begin("NAME");
            Text(label);
            End(name);
            auto dgan = Begin("DGAN");
            std::vector<size_t> tracks;
            for (unsigned j = 0; j < slots; j++)
                if (Word(src, seq + 12 * j) >> 16)
                    tracks.push_back(seq + 12 * j);
            info = Begin("INFO");
            Integer(tracks.size());
            Integer(0);
            End(info);
            for (auto slot : tracks)
                Track(src, slot);
            End(dgan);
        }
        End(anpk);
    }
} // namespace stories::install::cuts
