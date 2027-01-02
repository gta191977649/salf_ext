#include "Installer/LibertyVehicles.h"
#include "Installer/VehicleRig.h"
#include "Installer/StoryArchive.h"
#include "Installer/StoryPackage.h"
#include "Installer/LeedsMesh.h"
#include "Installer/RwSection.h"
#include "Installer/TextureConverter.h"
#include <bit>
#include <algorithm>

namespace stories::install
{
    namespace
    {
        using namespace package;
        struct tImages
        {
            Rows names;
            std::map<std::string, Bytes> entries;
            void Add(const std::string& name, Bytes image)
            {
                if (!entries.contains(name))
                    names.push_back(name);
                entries[name] = std::move(image);
            }
            Bytes Dictionary() const
            {
                Bytes count;
                Number(count, 0x20000 + names.size());
                auto body = Chunk(1, count);
                for (auto& name : names)
                    Append(body, entries.at(name));
                Append(body, Chunk(3, {}));
                return Chunk(22, body);
            }
        };
        void Materials(View data, std::set<std::string>& names)
        {
            for (auto& part : tRwSection::Read(data))
            {
                if (part.type == 7)
                {
                    for (auto& child : tRwSection::Read(part.body))
                        if (child.type == 6)
                        {
                            auto texture = tRwSection::Find(child.body, 2);
                            auto name = Lower(NameAt(texture, 0, texture.size()));
                            if (!name.empty())
                                names.insert(name);
                        }
                }
                else if (part.type == 16 || part.type == 26 || part.type == 15 || part.type == 8)
                    Materials(part.body, names);
            }
        }
        Bytes ComponentBounds(const CVehicleRig& rig, const std::string& key)
        {
            std::vector<leeds::Point> points;
            Bytes boxes;
            auto put = [](Bytes& dest, const leeds::Point& p)
            {
                for (auto x : p)
                    Number(dest, std::bit_cast<u32>(float(x)));
            };
            const std::set<std::string> solid{"chassis_hi", "tail", "skid_left", "skid_right", "topknot"};
            for (auto& part : rig.m_Parts)
            {
                if (!solid.contains(rig.m_Frames[part.frame].name))
                    continue;
                auto vertices = rig.Vertices(part.frame, true);
                auto bounds = leeds::Bounds(vertices);
                put(boxes, bounds.low);
                put(boxes, bounds.high);
                Number(boxes, 63);
                points.insert(points.end(), vertices.begin(), vertices.end());
            }
            Require(!points.empty(), "No aircraft components");
            auto bounds = leeds::Bounds(points);
            Bytes col = AsBytes("COL3");
            Number(col, 112 + boxes.size());
            Append(col, AsBytes(key));
            col.resize(32);
            put(col, bounds.low);
            put(col, bounds.high);
            put(col, bounds.center);
            Number(col, std::bit_cast<u32>(float(bounds.radius)));
            Number(col, u32(boxes.size() / 28) << 16);
            Number(col, 0);
            Number(col, 2);
            Number(col, 0);
            Number(col, 116);
            col.resize(120);
            Append(col, boxes);
            return col;
        }
        void AddResident(tImages& images, View game, u32 texture)
        {
            const auto name = Lower(NameAt(game, texture + 16, 32));
            Require(!name.empty() && name.size() < 32, "Invalid resident LCS texture");
            images.Add(name, leeds::Texture(name, leeds::Raster(game, Word(game, texture))));
        }
        tImages Shared(View game)
        {
            tImages images;
            const auto pool = Word(game, 96), table = Word(game, pool), count = Word(game, pool + 8);
            for (u32 i = 0; i < count; i++)
            {
                if (NameAt(game, table + 28 * i + 8, 8) != "generic")
                    continue;
                const auto head = Word(game, table + 28 * i) + 8;
                for (auto link = Word(game, head); link != head; link = Word(game, link))
                {
                    Require(link >= 8 && Word(game, link - 4) == head - 8 && images.names.size() < 128 &&
                                !images.entries.contains(Lower(NameAt(game, link + 8, 32))),
                            "Invalid LCS shared texture");
                    AddResident(images, game, link - 8);
                }
            }
            Require(!images.names.empty(), "No generic LCS texture bank");
            return images;
        }
        struct tWheel
        {
            Bytes mesh;
            tImages images;
        };
        tWheel Wheel(View game, u32 model, const fs::path& work)
        {
            tWheel result;
            const auto ptr = Word(game, Word(game, 60) + model * 4);
            const auto atomic = Word(game, Word(game, ptr + 36)), geo = Word(game, atomic + 20);
            const auto table = Word(game, geo + 12), count = Word(game, geo + 16);
            Require(count && count <= 128, "Bad LCS wheel materials");
            for (u32 i = 0; i < count; i++)
                if (auto texture = Word(game, Word(game, table + i * 4)))
                    AddResident(result.images, game, texture);
            CVehicleRig rig(SmallFile(work / "wheels" / (std::to_string(model) + ".dff")));
            Require(rig.m_Parts.size() == 1, "Expected one wheel atomic");
            result.mesh = std::move(rig.m_Geometry.at(rig.m_Parts.front().geometry));
            return result;
        }
    } // namespace
    void CLibertyVehicles::Convert(const fs::path& root, const fs::path& work, View game, CStoryLights& lights,
                                   const std::function<void()>& poll)
    {
        using namespace package;
        const auto host = root.parent_path().parent_path();
        std::map<int, Rows> definitions;
        std::map<std::string, int> chassis;
        for (auto& line : Read(host / "data/vehicles.ide"))
        {
            auto row = Fields(line);
            if (row.size() < 11 || !Digits(row[0]))
                continue;
            const auto id = std::stoi(row[0]);
            definitions[id] = row;
            chassis.try_emplace(row[5], id);
        }
        // SA subclass, animation and audio donors for names without a direct match.
        static const std::map<std::string, int> donors{
            {"SPIDER", 480},  {"IDAHO", 549},   {"STINGER", 555}, {"INFERNS", 411}, {"BLISTA", 418},
            {"KURUMA", 516},  {"HEARSE", 442},  {"BELLYUP", 498}, {"MRWONGS", 498}, {"MAFIACR", 405},
            {"YAKUZCR", 506}, {"BORGNIN", 438}, {"TOYZ", 459},    {"CAMPVAN", 482}, {"SHELBY", 475},
            {"PONTIAC", 603}, {"ESPRIT", 506},  {"HOTROD", 434},  {"FORELLI", 405}, {"ANGEL", 463},
            {"NOODLBO", 448}, {"SANCH2", 468},  {"FBICAR", 490},  {"TRAIN", 538},   {"BARRACK", 433},
            {"POLICAR", 596}, {"YARDICR", 412}, {"DIABLCR", 475}, {"COLOMCR", 470}, {"HOODSCR", 482},
            {"PANLANT", 482}, {"BALLOT", 482},  {"SINDACO", 405}, {"ANGEL2", 463},  {"GHOST", 430},
            {"VCNMAV", 488},  {"AEROPL", 577},  {"HELI", 487},    {"DODO", 593},    {"FERRY", 484}};
        for (auto& [key, id] : donors)
            chassis[key] = id;
        CImgArchive original(root / "models/gta3.img"), base(host / "models/gta3.img");
        const auto names = CStoryArchive::Names(original.Directory());
        Directories(work, "models/slots");
        Directories(work, "data/slots");
        CStoryArchive archive(work / "models/slots/gta3.img", names.size() + 174);
        for (auto& key : names)
        {
            poll();
            auto data = original.ReadMember(key);
            lights.Attach(key, data);
            archive.Add(key, data);
        }
        std::map<u32, tWheel> wheels;
        const auto shared = Shared(game);
        Rows cars{"cars"}, bindings;
        auto roster = Read(root / "data/vehicles.tsv");
        Require(roster.size() == 88, "Incomplete LCS vehicles");
        for (size_t j = 1; j < roster.size(); j++)
        {
            poll();
            auto record = Fields(roster[j]);
            const auto& key = record.at(1);
            const int model = std::stoi(record[0]), kind = std::stoi(record.at(2));
            const int donor = kind == 0 && key == "DODO" ? 400 : chassis.at(key);
            auto row = definitions.at(donor);
            const auto ptr = Word(game, Word(game, 60) + 4 * model), id = Word(game, ptr + 30) & 65535;
            const auto texture = original.ReadMember("lct" + std::to_string(id) + ".txd");
            tImages textures;
            for (auto& tex : tRwSection::Read(View(texture).subspan(12, Word(texture, 4))))
                if (tex.type == 21)
                    textures.Add(Lower(NameAt(tex.body, 20, 32)), Bytes(tex.raw.begin(), tex.raw.end()));
            const auto stem = "lsv" + record[0];
            CVehicleRig rig(original.ReadModel("lcm" + record[0] + ".dff"));
            if (kind == 0 && row[3] == "car")
            {
                const auto wheel = std::stoul(record.at(4));
                if (!wheels.contains(wheel))
                    wheels.emplace(wheel, Wheel(game, wheel, work));
                const auto& tire = wheels.at(wheel);
                rig.AddWheel(CVehicleRig(base.ReadModel(Lower(row[1]) + ".dff")), tire.mesh,
                             std::stod(record.at(3)));
                rig.Restore(game, model);
                for (auto& name : tire.images.names)
                    textures.Add(name, tire.images.entries.at(name));
            }
            else if (kind != 1)
            {
                rig.Restore(game, model);
                if (kind != 5)
                    rig.Special(row[3], model);
            }
            const auto col =
                model == 198 ? ComponentBounds(rig, stem) : SmallFile(work / "vehicle-cols" / (stem + ".col"));
            rig.m_Extension = Chunk(3, Chunk(0x253f2fa, col));
            const auto body = rig.Serialize();
            std::set<std::string> materials;
            Materials(body, materials);
            for (auto& name : materials)
                if (!textures.entries.contains(name))
                    textures.Add(name, shared.entries.at(name));
            row[0] = std::to_string(27000 + model);
            row[1] = row[2] = stem;
            row[5] = key;
            cars.push_back(Join(row, ", "));
            bindings.push_back(record[0] + " " + row[0] + " " + std::to_string(donor));
            archive.Add(stem + ".dff", body);
            archive.Add(stem + ".txd", textures.Dictionary());
        }
        cars.push_back("end");
        Write(work / "data/slots/vehicles.ide", cars);
        Write(work / "data/slots/models.tsv", bindings);
        archive.Close();
    }
} // namespace stories::install
