#include "Installer/ViceBank.h"
#include "Installer/StoryArchive.h"
#include "Installer/RwSection.h"
#include "Installer/TextureConverter.h"
#include <algorithm>
namespace stories::install
{
    void CViceBank::Rider(Bytes& bank)
    {
        const auto count = Word(bank, 32);
        Require(NameAt(bank, 0, 4) == "ANP3" && Word(bank, 4) + 8ull <= bank.size(), "Invalid VCS pose bank");
        bank.resize(8 + Word(bank, 4));
        size_t cursor = 36;
        std::map<std::string, Bytes> clips;
        for (u32 i = 0; i < count; ++i)
        {
            auto name = package::Lower(NameAt(bank, cursor, 24));
            auto end = cursor + 36 + 36ull * Word(bank, cursor + 24) + Word(bank, cursor + 28);
            Require(end <= bank.size(), "Invalid VCS pose");
            if (name == "v208" || name == "v209" || name == "v212" || name == "v213")
                clips.emplace(name, Bytes(bank.begin() + cursor, bank.begin() + end));
            cursor = end;
        }
        Require(cursor == bank.size() && clips.size() == 4, "Missing VCS rider clips");
        for (auto& [key, clip] : clips)
        {
            const bool right = key == "v209" || key == "v213", mount = key == "v208" || key == "v209";
            std::string name = std::string(mount ? "js_on_" : "js_off_") + (right ? "r" : "l");
            memset(clip.data(), 0, 24);
            memcpy(clip.data(), name.data(), name.size());
            cursor = 36;
            for (u32 n = 0; n < Word(clip, 24); ++n)
            {
                auto kind = Word(clip, cursor + 24), length = Word(clip, cursor + 28),
                     tag = Word(clip, cursor + 32);
                auto stride = kind == 3 ? 10u : 16u;
                Require((kind == 3 || kind == 4) && length && cursor + 36 + Size(length) * stride <= clip.size(),
                        "Invalid VCS rider keys");
                if (right && tag >= 20 && tag < 60)
                {
                    auto paired = (tag / 10) % 2 ? tag - 10 : tag + 10;
                    memcpy(clip.data() + cursor + 32, &paired, 4);
                }
                cursor += 36;
                // SA anchors the driver at the seat. Preserve the source motion relative to that pose.
                int16_t seat[3]{};
                if (!tag)
                {
                    Require(kind == 4, "Missing rider translation");
                    memcpy(seat, clip.data() + cursor + (mount ? length - 1 : 0) * stride + 10, 6);
                }
                for (u32 i = 0; i < length; ++i, cursor += stride)
                {
                    int16_t q[8]{};
                    memcpy(q, clip.data() + cursor, stride);
                    if (!tag)
                        for (int j = 0; j < 3; ++j)
                            q[j + 5] -= seat[j];
                    if (right)
                    {
                        if (!tag)
                        {
                            q[5] = -q[5];
                            std::swap(q[0], q[1]);
                            std::swap(q[2], q[3]);
                        }
                        if (tag == 1)
                        {
                            std::reverse(q, q + 4);
                            q[0] = -q[0];
                            q[3] = -q[3];
                        }
                        else if (tag != 8)
                        {
                            q[0] = -q[0];
                            q[1] = -q[1];
                        }
                    }
                    memcpy(clip.data() + cursor, q, stride);
                }
            }
            Require(cursor == clip.size(), "Invalid rider track size");
            Append(bank, clip);
        }
        u32 size = bank.size() - 8, total = count + 4;
        memcpy(bank.data() + 4, &size, 4);
        memcpy(bank.data() + 32, &total, 4);
    }

    void CViceBank::Convert(const fs::path& root, const fs::path& work, package::Aliases aliases,
                            const std::function<void()>& poll)
    {
        Directories(work, "models/slots");
        for (bool rider : {false, true})
        {
            auto file = rider ? "baxter.img" : "gta3.img";
            CImgArchive input(root / "models" / file);
            auto names = CStoryArchive::Names(input.Directory());
            CStoryArchive output(work / "models/slots" / file, names.size());
            bool poses = false;
            for (auto& raw : names)
            {
                poll();
                auto name = package::Lower(raw);
                auto outputName = rider ? name : raw;
                auto data = input.ReadMember(raw);
                if (rider && name == "vcposes.ifp")
                {
                    Rider(data);
                    poses = true;
                }
                if (!rider && aliases.contains(name))
                {
                    auto renamed = aliases.at(name);
                    aliases.erase(name);
                    outputName = name = renamed;
                    auto col = SmallFile(work / "vehicle-cols" / (name.substr(0, name.size() - 4) + ".col"));
                    auto size = Word(data, 4);
                    Require(Word(data, 0) == 16 && size + 12ull <= data.size(), "Invalid vehicle clump");
                    auto chunks = tRwSection::Read(View(data).subspan(12, size));
                    Require(!chunks.empty() && chunks.back().type == 3, "Missing vehicle extension");
                    auto original = tRwSection::Find(chunks.back().body, 0x253f2fa);
                    Require(original.size() == col.size(), "Vehicle collision size mismatch " + name);
                    memcpy(data.data() + (original.data() - data.data()), col.data(), col.size());
                }
                output.Add(outputName, data);
            }
            Require(aliases.empty() && (!rider || poses), "Incomplete VCS vehicle archive");
            output.Close();
        }
    }
} // namespace stories::install
