#include "Installer/ViceScenes.h"
#include "Installer/ViceActors.h"
#include "Installer/ViceSkin.h"
#include "Installer/ViceFace.h"
#include "Installer/ImgArchive.h"
#include "Installer/Installer.h"
#include "Installer/TextureConverter.h"
#include "Installer/CutsceneConverter.h"
#include <numbers>

namespace stories::install
{
    namespace
    {
        using namespace motion;
        using Archive = std::map<std::string, Bytes>;
        const std::map<std::string, u32> Office{
            {"csplr", 17},       {"csjerry", 18},        {"cs_swivchair", 19},      {"cs_cigar", 19081},
            {"cs_phone", 19082}, {"cs_receiver", 19083}, {"cs_plasticchair", 19084}};

        void Float(Bytes& out, double value)
        {
            Number(out, std::bit_cast<u32>(float(value)));
        }
        void Name(Bytes& out, const std::string& value, u32 size)
        {
            Require(value.size() < size, "Long VCS actor name");
            auto start = out.size();
            out.resize(start + size);
            memcpy(out.data() + start, value.data(), value.size());
        }
        struct tScene
        {
            std::string key;
            tPosition offset{};
            std::vector<std::pair<std::string, std::string>> cast;
            View anim;
            std::map<std::string, u32> trees;
            u32 frames = 0;
        };
        struct tRoom
        {
            int area;
            tPosition centre;
            double radius;
        };

        int Area(const std::vector<tRoom>& rooms, const tPosition& position)
        {
            double nearest = std::numeric_limits<double>::max();
            int area = 0;
            for (const auto& room : rooms)
            {
                const auto& c = room.centre;
                auto distance = std::hypot(c[0] - position[0], c[1] - position[1], c[2] - position[2]);
                if (distance < nearest)
                {
                    nearest = distance;
                    area = distance > room.radius ? 0 : room.area;
                }
            }
            return area;
        }

        std::map<std::string, View> Members(CISOReader& disc, Bytes& bank)
        {
            auto dir = disc.Read(disc.Find("PS2/MOCAPPS2.DIR"));
            auto extent = disc.Find("PS2/MOCAPPS2.IMG");
            Require(extent.size == 32413696 && dir.size() % 32 == 0, "Invalid VCS mocap bank");
            bank.resize(extent.size);
            disc.Fetch(extent.at, bank.data(), extent.size);
            std::map<std::string, View> records;
            for (size_t at = 0; at < dir.size(); at += 32)
            {
                const auto sector = Word(dir, at), length = Word(dir, at + 4);
                Require(length && Size(sector) + length <= bank.size() / 2048, "Bad VCS mocap member");
                records.emplace(NameAt(dir, at + 8, 24), View(bank).subspan(2048 * sector, 2048 * length));
            }
            return records;
        }
        tScene Scene(const std::string& key, View cut, View cam, View anim,
                     std::map<std::string, std::set<u32>>& active)
        {
            tScene scene;
            scene.key = key;
            scene.anim = anim;
            const auto pos = Word(cam, 40);
            const auto count = cuts::Number(cam, pos);
            Require(count >= 1 && count <= 4096 && std::floor(count) == count, "Invalid VCS camera keys");
            const double length = cuts::Number(cam, pos + 4 + (u32(count) - 1) * 40);
            Require(length > 0 && length < 540, "Invalid VCS camera duration");
            scene.frames = u32(length * 60 + .5) + 1;
            Require(Word(cut, 8) >= 32 && Word(cut, 8) <= cut.size(), "Invalid VCS cast section");
            std::istringstream lines(CViceActors::Lower(NameAt(cut, 32, Word(cut, 8) - 32)));
            bool reading = false, offset = false;
            for (std::string line; std::getline(lines, line);)
            {
                std::replace(line.begin(), line.end(), ',', ' ');
                std::istringstream fields(line);
                std::string first, model, clip;
                if (!(fields >> first) || first[0] == '#')
                    continue;
                if (first == "offset")
                    offset = bool(fields >> scene.offset[0] >> scene.offset[1] >> scene.offset[2]);
                if (!reading)
                {
                    reading = first == "model";
                    continue;
                }
                if (first == "end")
                    break;
                Require(bool(fields >> model >> clip) && clip.size() < 16 &&
                            clip.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos,
                        "Bad VCS actor " + key);
                scene.cast.emplace_back(model, clip);
            }
            Require(offset && !scene.cast.empty(), "Incomplete VCS scene " + key);
            for (size_t i = 32; i + 4 <= anim.size(); i += 4)
            {
                auto tree = Word(anim, i);
                if (tree < 32 || tree > anim.size() - 36)
                    break;
                const auto seq = Word(anim, tree), n = Word(anim, tree + 28) & 65535;
                if (seq < 32 || seq >= anim.size() || !n || n > 256)
                    break;
                Require(n <= (anim.size() - seq) / 12, "Bad VCS scene tracks");
                const auto name = CViceActors::Lower(NameAt(anim, tree + 4, 24));
                scene.trees[name] = tree;
            }
            for (const auto& [model, clip] : scene.cast)
            {
                Require(scene.trees.contains(clip), "Missing VCS clip " + key + "/" + clip);
                auto tree = scene.trees.at(clip), seq = Word(anim, tree), n = Word(anim, tree + 28) & 65535;
                for (u32 i = 0; i < n; ++i)
                {
                    const auto p = seq + 12 * i, meta = Word(anim, p);
                    if ((meta & 1) && (meta >> 16))
                        active[model].insert(Word(anim, p + 8) & 65535);
                }
            }
            return scene;
        }

        tViceTracks Tracks(View anim, u32 tree)
        {
            tViceTracks tracks;
            auto seq = Word(anim, tree), count = Word(anim, tree + 28) & 65535;
            for (u32 i = 0; i < count; ++i)
            {
                const auto p = seq + 12 * i, meta = Word(anim, p), tag = Word(anim, p + 8) & 65535;
                if (!(meta & 1) || !(meta >> 16))
                    continue;
                auto& channel = tracks[tag];
                channel.times.clear();
                channel.motion = tMotionTrack::Read(anim, Word(anim, p + 4), meta >> 16, meta & 2, &channel.times);
            }
            Require(tracks.contains(0), "No VCS root motion");
            return tracks;
        }
        void Clavicles(CAnpBank::Tracks& tracks, const tBindPose& local, int end)
        {
            if (!local.contains(41) || !local.contains(51) || !tracks.contains(21) || !tracks.contains(31) ||
                !tracks.contains(4))
                return;
            // VCS clavicles follow the upper spine. SA parents them to the neck.
            for (u32 tag : {21, 31})
            {
                auto offset = local.at(tag);
                for (int i = 0; i < 3; ++i)
                    offset[i] -= local.at(4)[i];
                tMotionTrack sequence{true};
                sequence.keys.reserve(end + 1);
                for (int t = 0; t <= end; ++t)
                {
                    auto q = tracks.at(4).Sample(t, {}).rotation;
                    for (int i = 0; i < 3; ++i)
                        q[i] = -q[i];
                    sequence.keys.push_back(
                        {t, Rotate(q, tracks.at(tag).Sample(t, {}).rotation), Transform({t, q}, offset)});
                }
                tracks[tag] = std::move(sequence);
            }
        }

        CAnpBank::Tracks Motion(const tViceTracks& source, const tViceRig& rig, int& end)
        {
            CAnpBank::Tracks tracks;
            for (const auto& [tag, channel] : source)
            {
                if (tag && (!rig.ped || !rig.mapping.contains(tag)))
                    continue;
                auto& dst = tracks[tag ? rig.mapping.at(tag) : 0];
                dst.translated = !tag || channel.motion.translated;
                auto sample = [&](int tick)
                {
                    if (!dst.keys.empty() && dst.keys.back().tick >= tick)
                        return;
                    auto key = channel.Sample(tick);
                    if (!tag)
                        key.position = {};
                    dst.keys.push_back(key);
                };
                sample(0);
                for (double tick : channel.times)
                {
                    sample(int(std::floor(tick)));
                    sample(int(std::ceil(tick)));
                }
                end = std::max(end, dst.keys.back().tick);
            }
            if (!rig.ped)
                return tracks;
            Clavicles(tracks, rig.local, end);
            for (const auto& [tag, q] : rig.bind)
            {
                auto& keys = tracks[tag].keys;
                if (keys.empty())
                    keys.push_back({0, q});
                if (keys.back().tick < end)
                {
                    keys.push_back(keys.back());
                    keys.back().tick = end;
                }
            }
            Require(tracks.size() == 32, "Invalid VCS actor bone count");
            return tracks;
        }
        void Root(Bytes& out, tViceTrack root, u32 frames, const tPosition& offset)
        {
            // ACT2's source has 120 Hz integer times and half-precision normalized keys.
            auto& keys = root.motion.keys;
            for (size_t i = 0; i < keys.size(); ++i)
            {
                auto& q = keys[i].rotation;
                for (double& x : q)
                {
                    int exponent = 0;
                    std::frexp(x, &exponent);
                    int shift = std::min(24, 11 - exponent);
                    x = std::ldexp(std::nearbyint(std::ldexp(x, shift)), -shift);
                }
                if (i && Dot(keys[i - 1].rotation, q) < 0)
                    for (double& x : q)
                        x = -x;
                root.times[i] = std::nearbyint(root.times[i] * 2.);
            }
            for (u32 i = 0; i < frames; ++i)
            {
                const auto sample = root.Sample(i * 2., {}, true);
                for (int j = 0; j < 3; ++j)
                    Float(out, sample.position[j] + offset[j]);
                const auto [x, y, z, w] = sample.rotation;
                constexpr auto deg = 180. / std::numbers::pi;
                Float(out, std::atan2(2 * (w * x + y * z), 1 - 2 * (x * x + y * y)) * deg);
                Float(out, std::asin(std::clamp(2 * (w * y - z * x), -1., 1.)) * deg);
                Float(out, std::atan2(2 * (w * z + x * y), 1 - 2 * (y * y + z * z)) * deg);
            }
        }

        struct tBlock
        {
            u32 count = 0;
            Bytes records;
            void Add(const std::string& name, CAnpBank::Tracks tracks)
            {
                CAnpBank bank;
                bank.m_Clips.emplace(name, std::move(tracks));
                auto encoded = bank.Encode("cutscene");
                Append(records, View(encoded).subspan(36));
                ++count;
            }
            Bytes Finish(const std::string& key) const
            {
                Bytes data = AsBytes("ANP3");
                Number(data, records.size() + 28);
                Name(data, key, 24);
                Number(data, count);
                Append(data, records);
                return data;
            }
        };
        void Baxter(const fs::path& file, Archive& archive, const Archive& story,
                    const std::map<std::string, tViceRig>& rigs)
        {
            {
                CImgArchive base(file);
                const auto& dir = base.Directory();
                for (size_t at = 8; at < dir.size(); at += 32)
                {
                    const auto name = NameAt(dir, at + 8, 24);
                    archive.try_emplace(name, base.ReadMember(name));
                }
            }
            auto& col = archive.at("bxbase.col");
            size_t objects = col.size();
            size_t at = 0;
            while (at + 8 <= col.size() && Word(col, at))
            {
                auto size = Word(col, at + 4);
                Require(size >= 24 && size <= col.size() - at - 8, "Bad Baxter collision");
                if (NameAt(col, at + 8, 22).starts_with("vco"))
                    objects = std::min(objects, at);
                at += 8 + size;
            }
            Require(objects < at, "Missing Baxter script object bounds");
            Bytes props;
            col.resize(at);
            std::map<u32, std::string> sorted;
            for (const auto& [name, slot] : Office)
                sorted.emplace(slot, name);
            for (const auto& [slot, name] : sorted)
            {
                auto key = "office" + std::to_string(slot), source = "vsc" + std::to_string(rigs.at(name).slot);
                for (auto ext : {".dff", ".txd"})
                    archive[key + ext] = story.at(source + ext);
                if (slot < 100)
                    continue;
                const auto radius = CViceSkin::Radius(archive.at(key + ".dff"));
                Append(props, AsBytes("COL3"));
                Number(props, 112);
                Name(props, key, 24);
                for (double n : {-radius, radius, 0.})
                    for (int i = 0; i < 3; ++i)
                        Float(props, n);
                Float(props, radius);
                props.resize(props.size() + 48);
            }
            col.insert(col.begin() + objects, props.begin(), props.end());
            CViceActors::Write(file, CImgArchive::Pack(archive));
        }
    } // namespace

    void CViceScenes::Convert(CISOReader& disc, const fs::path& work, View player, Bytes poses,
                              const std::function<void()>& poll)
    {
        const auto input = work / "input/cast", out = work / "out";
        Bytes bank;
        auto entries = Members(disc, bank);
        std::vector<tScene> scenes;
        std::map<std::string, std::set<u32>> active;
        for (const auto& [file, cut] : entries)
        {
            if (!file.ends_with(".CUT") || file == "INTRO.CUT")
                continue;
            auto key = file.substr(0, file.size() - 4);
            scenes.push_back(Scene(key, cut, entries.at(key + ".CAM"), entries.at(key + ".ANIM"), active));
        }
        Require(scenes.size() == 48, "Incomplete US scene inventory");
        std::vector<tRoom> rooms;
        std::ifstream file(out / "data/maps/rooms.tsv");
        tRoom room;
        std::string id, kind;
        while (file >> id >> kind >> room.area >> room.centre[0] >> room.centre[1] >> room.centre[2] >>
               room.radius)
            rooms.push_back(room);
        Require(file.eof() && !rooms.empty(), "Bad room list for VCS scenes");

        tViceSkeleton donor(player);
        std::map<std::string, tViceRig> rigs;
        Archive story, office;
        std::ostringstream objects, peds;
        objects << "objs\r\n";
        peds << "peds\r\n";
        u32 ped = 4763, prop = 3136;
        for (const auto& [name, tags] : active)
        {
            poll();
            auto& rig = rigs[name];
            auto mesh = CViceSkin::Actor(SmallFile(input / (name + ".dff")), donor, tags, rig);
            rig.slot = rig.ped ? ped++ : prop++;
            auto key = "vsc" + std::to_string(rig.slot);
            story[key + ".dff"] = std::move(mesh);
            story[key + ".txd"] = SmallFile(input / (name + ".txd"));
            if (rig.ped)
                peds << rig.slot << ", " << key << ", " << key
                     << ", CIVMALE, STAT_SENSIBLE_GUY, man, 0, 0, man, 1,4, PED_TYPE_GEN, VOICE_GEN_MALE01, "
                        "VOICE_GEN_MALE01\r\n";
            else
                objects << rig.slot << ", " << key << ", " << key << ", 100.0, 0\r\n";
        }
        Require(ped <= 4804 && prop <= 3164, "Insufficient VCS story slots");
        CViceActors::Write(out / "data/maps/story.ide",
                           AsBytes(objects.str() + "end\r\n" + peds.str() + "end\r\n"));
        std::map<std::string, tBlock> groups;
        std::ostringstream index;
        for (size_t i = 0; i < scenes.size(); ++i)
        {
            poll();
            const auto& scene = scenes[i];
            const auto key = CViceActors::Lower(scene.key);
            const auto folder = fs::path(".install/retarget") / key;
            Directories(out, folder);
            const bool first = key == "jera1";
            const auto block = first ? "vcoffice" : "vcsgrp" + std::to_string(i / 8);
            auto& group = groups[block];
            index << scene.key << '\t' << block << '\t' << Area(rooms, scene.offset) << '\t' << scene.frames
                  << '\t' << scene.cast.size() << "\r\n";
            auto actors = AsBytes("ACT2");
            Number(actors, scene.frames);
            Number(actors, scene.cast.size());
            std::set<std::string> included;
            for (const auto& [model, clip] : scene.cast)
            {
                const auto& rig = rigs.at(model);
                const auto tree = scene.trees.at(clip);
                auto source = Tracks(scene.anim, tree);
                const auto seconds = cuts::Number(scene.anim, tree + 32);
                Require(seconds >= 0 && seconds < 540, "Invalid VCS scene duration");
                int duration = int(std::nearbyint(double(seconds) * 60));
                const auto* layout = &rig;
                for (const auto& [other, track] : scene.cast)
                    if (track == clip && rigs.at(other).mapping.size() > layout->mapping.size())
                        layout = &rigs.at(other);
                auto sequences = Motion(source, *layout, duration);
                Number(actors, first ? Office.at(model) : rig.slot);
                Name(actors, clip, 16);
                Number(actors, duration);
                Root(actors, source.at(0), scene.frames, scene.offset);
                if (rig.ped && included.insert(clip).second)
                    group.Add(first ? clip : key + "_" + clip, std::move(sequences));
                // A body-only model can share a clip with a full facial rig. Check the jaw on both.
                if (rig.ped && rig.mapping.contains(8) && source.contains(8))
                {
                    Directories(out, folder / "faces");
                    auto& mesh = story.at("vsc" + std::to_string(rig.slot) + ".dff");
                    CViceFace::Bake(SmallFile(input / (model + ".dff")), mesh, source,
                                    out / folder / "faces" / (clip + ".bin"), scene.frames, poll);
                }
            }
            CViceActors::Write(out / folder / "actors.bin", actors);
        }
        CViceActors::Write(out / "data/cutscenes.tsv", AsBytes(index.str()));
        for (const auto& [name, group] : groups)
            (name == "vcoffice" ? office : story)[name + ".ifp"] = group.Finish(name);
        CViceActors::Write(out / "models/story.img", CImgArchive::Pack(story));
        office["vcposes.ifp"] = std::move(poses);
        Baxter(out / "models/baxter.img", office, story, rigs);
    }
} // namespace stories::install
