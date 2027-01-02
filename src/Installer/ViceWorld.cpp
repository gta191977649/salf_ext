#include "Installer/ViceWorld.h"
#include "Installer/ViceScript.h"
#include "Installer/ViceGeometry.h"
#include "Installer/StoryArchive.h"
#include "Installer/TextureConverter.h"
#include <charconv>
#include <format>
#include <deque>

namespace stories::install
{
    namespace
    {
        using namespace vice;
        using Rows = std::vector<tPlacement>;
        using Assets = std::map<std::string, Bytes>;
        using Strings = std::vector<std::string>;

        void Save(const fs::path& path, const std::string& text)
        {
            std::ofstream out(path);
            out << text;
            out.close();
            Require(bool(out), "Cannot write VCS " + path.filename().string());
        }

        struct tHost
        {
            std::deque<int> free, reclaimed;
            std::map<int, Strings> profiles;
            std::set<int> used;

            explicit tHost(const fs::path& host)
            {
                std::map<int, std::string> names;
                std::set<int> excluded;
                const std::set<std::string> omitted{"la", "vegas", "sf", "country", "interior"};
                for (auto& file : fs::recursive_directory_iterator(host / "data"))
                {
                    if (Lower(file.path().extension().string()) != ".ide" || !file.is_regular_file())
                        continue;
                    std::ifstream in(file.path());
                    const bool scenery = omitted.contains(Lower(file.path().parent_path().filename().string()));
                    for (std::string line; std::getline(in, line);)
                    {
                        auto first = line.find_first_not_of(" \t");
                        if (first == line.npos || !std::isdigit((unsigned char)line[first]))
                            continue;
                        int id;
                        auto [next, ec] = std::from_chars(line.data() + first, line.data() + line.size(), id);
                        if (ec != std::errc{} || next == line.data() + line.size() ||
                            (*next != ',' && !std::isspace(static_cast<unsigned char>(*next))))
                            continue;
                        (scenery ? excluded : used).insert(id);
                        auto name = line.find_first_not_of(" \t,", next - line.data());
                        if (name != line.npos)
                            names[id] = Lower(line.substr(name, line.find_first_of(" \t,", name) - name));
                    }
                    Require(in.eof(), "Unreadable SA IDE");
                }
                for (int i = 19999; i >= 1100; --i)
                {
                    if (used.contains(i) || (i >= 19000 && i <= 19084) || (i >= 4763 && i < 4804) ||
                        (i >= 3136 && i < 3164))
                        continue;
                    (excluded.contains(i) ? reclaimed : free).push_back(i);
                }
                used.insert(excluded.begin(), excluded.end());
                std::map<std::string, Strings> donors;
                std::ifstream object(host / "data/object.dat");
                for (std::string line; std::getline(object, line);)
                {
                    line = line.substr(0, line.find(';'));
                    std::replace(line.begin(), line.end(), ',', ' ');
                    std::istringstream in(line);
                    std::string key;
                    if (!(in >> key) || !std::isalnum((unsigned char)key[0]))
                        continue;
                    Strings args;
                    for (std::string v; in >> v;)
                        args.push_back(v);
                    if (args.size() >= 12)
                        donors[Lower(key)] = std::move(args);
                }
                Require(object.eof() && !donors.empty(), "Missing SA object profiles");
                for (auto& [id, name] : names)
                    if (donors.contains(name))
                        profiles[id] = donors.at(name);
            }
            int Slot(bool variant = false, bool script = false)
            {
                if (script && free.empty())
                    free.swap(reclaimed);
                Require(!free.empty(), "No SA model slots available");
                if (variant)
                {
                    int id = free.back();
                    free.pop_back();
                    return id;
                }
                int id = free.front();
                free.pop_front();
                return id;
            }
        };

        struct tBank
        {
            std::vector<tModel> models;
            std::map<std::string, size_t> indices;
            std::map<std::string, std::vector<leeds::tTextureGroup>> textures;
            std::map<std::string, std::vector<size_t>> textured;
            Assets assets;
            std::map<std::pair<int, int>, size_t> cells;

            void Add(tVisual& asset, const std::string& group, int slot, bool base)
            {
                auto& row = asset.placement;
                const auto index = models.size();
                const auto& name = row.name;
                indices.emplace(name, index);
                models.push_back(asset.model);
                models.back().slot = row.slot = slot;
                assets.emplace(name + ".dff", std::move(asset.dff));
                if (!asset.textures.required.empty())
                {
                    textures[group].push_back(std::move(asset.textures));
                    textured[group].push_back(index);
                }
                auto cell = cells
                                .try_emplace(std::pair{int(std::floor(row.pos[0] / 800)),
                                                       int(std::floor(row.pos[1] / 800))},
                                             cells.size())
                                .first->second;
                auto& col = assets[base ? "bxbase.col" : std::format("vcgeo{:02}.col", cell)];
                Append(col, asset.col);
            }

            void Pack()
            {
                assets.merge(leeds::PackTextures(textures));
                for (auto& [group, entries] : textures)
                    for (size_t i = 0; i < entries.size(); ++i)
                        models.at(textured.at(group).at(i)).txd = entries[i].name;
            }

            void Write(const fs::path& out, const std::string& stem, const std::function<void()>& poll)
            {
                CStoryArchive img(out / "models" / (stem + ".img"), assets.size());
                for (auto& [key, blob] : assets)
                {
                    poll();
                    img.Add(key, blob);
                }
                img.Close();
                assets.clear();
                std::ostringstream ide;
                for (bool timed : {false, true})
                {
                    bool started = false;
                    for (const auto& model : models)
                    {
                        if ((model.hours.first >= 0) != timed)
                            continue;
                        if (!started)
                            ide << (timed ? "tobj\n" : "objs\n");
                        started = true;
                        Require(model.draw >= 4 && model.draw < 10000, "Invalid VCS draw distance");
                        ide << std::format("{}, {}, {}, {:.2f}, {}", model.slot, model.name, model.txd, model.draw,
                                           model.flags);
                        if (timed)
                            ide << ", " << model.hours.first << ", " << model.hours.second;
                        ide << '\n';
                    }
                    if (started)
                        ide << "end\n";
                }
                Save(out / "data/maps" / (stem + ".ide"), ide.str());
            }
        };

        std::string Instance(const tPlacement& row, int area, int lod, int precision)
        {
            std::string line = std::format("{}, {}, {}", row.slot, row.name, area);
            for (auto v : row.pos)
                line += std::format(", {:.{}f}", v, precision);
            for (auto v : row.rotation)
                line += std::format(", {:.{}f}", v, precision);
            return line + ", " + std::to_string(lod) + "\n";
        }

        bool Floor(View col, const tPlacement& row, const Point& spawn)
        {
            const auto& pos = row.pos;
            const auto [x, y, z, w] = row.rotation;
            const auto vertices = 4 + Word(col, 96), faces = 4 + Word(col, 100);
            auto vertex = [&](unsigned index) -> Point
            {
                const auto p = vertices + 6 * index;
                const double a = int16_t(HalfWord(col, p)) / 128., b = int16_t(HalfWord(col, p + 2)) / 128.,
                             c = int16_t(HalfWord(col, p + 4)) / 128.;
                if (std::abs(x) <= .05 && std::abs(y) <= .05)
                {
                    const auto theta = std::acos(std::clamp(w, -1., 1.)) * (z < 0 ? 2 : -2);
                    return {pos[0] + a * std::cos(theta) - b * std::sin(theta),
                            pos[1] + a * std::sin(theta) + b * std::cos(theta), pos[2] + c};
                }
                const double tx = 2 * (y * c - z * b), ty = 2 * (z * a - x * c), tz = 2 * (x * b - y * a);
                return {pos[0] + a - w * tx + y * tz - z * ty, pos[1] + b - w * ty + z * tx - x * tz,
                        pos[2] + c - w * tz + x * ty - y * tx};
            };
            for (u32 i = 0; i < HalfWord(col, 76); ++i)
            {
                const auto at = faces + i * 8;
                auto a = vertex(HalfWord(col, at)), b = vertex(HalfWord(col, at + 2)),
                     c = vertex(HalfWord(col, at + 4));
                const auto det = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
                if (det >= -1e-8)
                    continue;
                const auto u = ((spawn[0] - a[0]) * (c[1] - a[1]) - (spawn[1] - a[1]) * (c[0] - a[0])) / det;
                const auto v = ((b[0] - a[0]) * (spawn[1] - a[1]) - (b[1] - a[1]) * (spawn[0] - a[0])) / det;
                const auto gap = spawn[2] - a[2] - u * (b[2] - a[2]) - v * (c[2] - a[2]);
                if (u >= -1e-6 && v >= -1e-6 && u + v <= 1.000001 && gap > -.5 && gap < 4)
                    return true;
            }
            return false;
        }

        std::map<std::pair<int, int>, tPlacement> Baxter(const CViceData& game, CViceGeometry& geometry,
                                                         CViceLevel& level, const Point& spawn, tHost& host,
                                                         tBank& bank, const fs::path& maps)
        {
            std::map<std::pair<int, int>, tPlacement> result;
            std::string lines = "inst\n";
            int slot = 19000;
            bool floor = false, office = false;
            for (auto& [key, group] : game.groups)
            {
                const auto [dim, entity, model, tier] = key;
                if (group.land != 2 || tier != eTier::High || (dim && dim != game.office))
                    continue;
                bool nearCollision = false;
                if (auto ptr = Word(game.data, game.Model(model) + 20); ptr && game.entities.contains(entity))
                {
                    const auto center = Apply(game.entities.at(entity).matrix, Vector(game.data, ptr));
                    nearCollision =
                        std::hypot(center[0] - spawn[0], center[1] - spawn[1]) <= 320 + Float(game.data, ptr + 12);
                }
                if (!dim && !nearCollision &&
                    std::none_of(group.parts.begin(), group.parts.end(),
                                 [&](auto& part)
                                 {
                                     auto& b = part.bounds;
                                     return std::hypot(spawn[0] - b[0], spawn[1] - b[1]) <= 330 + b[3];
                                 }))
                    continue;
                auto visual = geometry.Make(key, group, &level, &spawn);
                if (visual.dff.empty() ||
                    (!dim && !(nearCollision && visual.contacts) && visual.spawnDistance > 320))
                    continue;
                auto& row = visual.placement;
                if (dim)
                {
                    // SA can query the swapped interior even in area zero. Keep its
                    // streaming bounds and let the original exterior supply contacts.
                    Require(Word(visual.col, 72) == (6 << 16) && !HalfWord(visual.col, 76),
                            "Unexpected office collision");
                    visual.col.resize(72);
                    visual.col.resize(120);
                    const u32 length = 112;
                    memcpy(visual.col.data() + 4, &length, 4);
                    office = true;
                }
                else if (!floor)
                    floor = Floor(visual.col, row, spawn);
                if (auto it = bank.indices.find(row.name); it != bank.indices.end())
                    row.slot = bank.models[it->second].slot;
                else
                {
                    while (host.used.contains(slot))
                        ++slot;
                    Require(slot < 19081, "No SA slots for Baxter");
                    bank.Add(visual, "bxtx", slot++, true);
                }
                lines += Instance(row, dim ? 2 : 0, -1, 9);
                result.emplace(std::pair{entity, model}, row);
            }
            Require(floor && office, "No VCS spawn floor or office");
            Save(maps / "baxter.ipl", lines + "end\n");
            bank.Pack();
            return result;
        }

        std::set<std::string> Garages(const CViceData& game, const CViceScript& script, const Rows& rows,
                                      tBank& city)
        {
            std::set<std::string> doors;
            for (auto [x, y, z, ax, ay, bx, by, top] : script.garages)
            {
                const double h = (z + top) / 2;
                Point centers[] = {{(x + ax) / 2, (y + ay) / 2, h},
                                   {ax + (bx - x) / 2, ay + (by - y) / 2, h},
                                   {bx + (ax - x) / 2, by + (ay - y) / 2, h},
                                   {(x + bx) / 2, (y + by) / 2, h}};
                std::string match;
                for (auto& row : rows)
                {
                    if (row.key.tier != eTier::High || row.key.dimension || row.object < 0 ||
                        Float(game.data, Word(game.data, 116) + row.object * 36) < 99999)
                        continue;
                    if (std::any_of(std::begin(centers), std::end(centers),
                                    [&](auto& c) { return Distance(row.pos, c) < 1.5; }))
                    {
                        Require(match.empty(), "Ambiguous VCS garage door");
                        match = row.name;
                    }
                }
                Require(city.indices.contains(match), "Missing VCS garage door");
                auto& model = city.models.at(city.indices.at(match));
                Require(!(model.flags & 0x6600), "Incompatible VCS garage model");
                model.flags |= 0x800;
                doors.insert(match);
            }
            return doors;
        }

        struct tProfiles
        {
            std::array<unsigned, 4> counts{};
            Strings order;
            std::map<std::string, std::string> profiles;
            const tHost& host;
            View game;

            void Add(const tPlacement& row, bool garage, bool script = false)
            {
                const int oid = row.object;
                if (script && oid < 0)
                    return;
                if (!script && !row.root && !garage && oid <= 0)
                {
                    ++counts[oid == 0 ? 2 : 0];
                    return;
                }
                const bool donor = !script && host.profiles.contains(row.root);
                Strings args =
                    donor ? host.profiles.at(row.root)
                          : Strings{"99999", "99999", ".99", ".1", "50", "0", "1", "0", "0", "1", "0", "0"};
                if (oid >= 0)
                {
                    const u32 p = Word(game, 116) + oid * 36;
                    Require(Size(p) + 33 <= game.size(), "Invalid VCS object profile");
                    const auto mass = Float(game, p), buoy = Float(game, p + 16);
                    if (script && mass >= 99999)
                        return;
                    if (script)
                        Require(mass > 0 && Float(game, p + 4) > 0, "Invalid script prop inertia");
                    for (int i = 0; i < 7; ++i)
                    {
                        double v = i == 4 ? (buoy ? .8 * mass / buoy : 50) : Float(game, p + 4 * i);
                        args[i] = std::format("{:.{}g}", v, script ? 7 : 6);
                    }
                    if (!donor)
                    {
                        args[7] = game[p + 28] ? "20" : "0";
                        args[8] = std::to_string(game[p + 29] <= 5 ? game[p + 29] : 0);
                        args[9] = game[p + 30] ? "1" : "0";
                        args[10] = game[p + 31] ? "1" : "0";
                    }
                }
                if (garage)
                {
                    args[7] = "0";
                    args[8] = "4";
                    args[9] = "1";
                    args[10] = "0";
                }
                if (row.health >= 0)
                {
                    args[6] = std::format("{:.6g}", 100. / std::max(1, row.health));
                    args[7] = "20";
                    args[8] = "0";
                }
                if (args[7] == "200" && !row.fragments)
                    args[7] = "20";
                if (!script)
                    ++counts[std::stoi(args[7]) || std::stoi(args[10]) ? 1 : 3];
                std::string line;
                for (auto& s : args)
                    line += " " + s;
                if (script)
                    line += " 0 0 0 none 100 0 0 0.1 0.07 0 1";
                if (!profiles.contains(row.name))
                    order.push_back(row.name);
                profiles[row.name] = line;
            }
            void Write(const fs::path& path) const
            {
                std::set<std::string> unique;
                std::string lines;
                for (auto& key : order)
                {
                    auto& data = profiles.at(key);
                    unique.insert(data);
                    lines += key + data + "\n";
                }
                Require(unique.size() < 150 && counts[1] + counts[3] < 2450, "VCS object profiles exceed SA pool");
                Save(path, lines + "*\n");
            }
        };

        std::vector<std::vector<int>> AssignLods(Rows& rows)
        {
            std::map<std::pair<int, int>, std::vector<int>> lods;
            auto distant = [](const auto& r)
            {
                return r.key.tier == eTier::Lod || r.key.tier == eTier::SuperLod ||
                       (r.key.tier == eTier::Underwater && r.related > 0 && r.related != r.key.model);
            };
            for (int i = 0; i < int(rows.size()); ++i)
                if (distant(rows[i]))
                    for (int id : {rows[i].key.model, rows[i].related})
                        if (id >= 0)
                            lods[{rows[i].key.dimension, id}].push_back(i);
            std::map<int, std::vector<int>> children;
            for (int i = 0; i < int(rows.size()); ++i)
            {
                auto& row = rows[i];
                if (distant(row) || row.object >= 0 || row.root)
                    continue;
                std::tuple<int, double, int> best{2, 0, -1};
                for (int id : {row.key.model, row.related})
                {
                    auto it = lods.find({row.key.dimension, id});
                    if (it == lods.end())
                        continue;
                    for (int j : it->second)
                    {
                        auto& lod = rows[j];
                        if (lod.key.model == row.key.model ||
                            (lod.related != row.key.model && row.related != lod.key.model))
                            continue;
                        const auto distance = Distance(row.pos, lod.pos);
                        if (row.hours == lod.hours && distance <= std::max(80., row.distance))
                            best = std::min(best, std::tuple{0, distance, j});
                        else if (row.hours.first >= 0 && lod.hours.first >= 0 && lod.related == row.key.model &&
                                 !distance)
                            best = std::min(best, std::tuple{1, distance, j});
                    }
                }
                row.parent = std::get<2>(best);
                if (row.parent >= 0)
                    children[row.parent].push_back(i);
            }
            // SA binds parent indices within each IPL. Never split an LOD family across files.
            std::vector<std::vector<int>> batches(1);
            for (int i = 0; i < int(rows.size()); ++i)
                if (rows[i].parent < 0)
                {
                    auto& group = children[i];
                    Require(group.size() < 255, "VCS LOD child count exceeds SA limit");
                    if (batches.back().size() + group.size() + 1 > 3500)
                        batches.emplace_back();
                    auto& batch = batches.back();
                    batch.push_back(i);
                    batch.insert(batch.end(), group.begin(), group.end());
                }
            return batches;
        }

        // Preserve the previous importer's integer-set iteration order for rooms with
        // equal populations. These tie breaks determine persistent SA interior IDs.
        std::vector<int> RoomOrder(const Rows& rows)
        {
            std::vector<int> slots(8, -1);
            auto insert = [&](int dim)
            {
                const unsigned mask = slots.size() - 1;
                unsigned perturb = dim;
                for (unsigned p = perturb & mask;; p = (5 * p + 1 + perturb) & mask)
                {
                    const unsigned end = p + 9 <= mask ? p + 9 : p;
                    for (unsigned i = p; i <= end; ++i)
                    {
                        if (slots[i] == dim)
                            return false;
                        if (slots[i] < 0)
                        {
                            slots[i] = dim;
                            return true;
                        }
                    }
                    perturb >>= 5;
                }
            };
            size_t count = 0;
            for (auto& row : rows)
                if (insert(row.key.dimension) && ++count * 5 >= (slots.size() - 1) * 3)
                {
                    auto old = std::move(slots);
                    slots.assign(old.size() * 4, -1);
                    for (int dim : old)
                        if (dim >= 0)
                            insert(dim);
                }
            std::erase(slots, -1);
            return slots;
        }

        void WriteIndex(const fs::path& work, const CViceData& game, const CViceScript& script,
                        const tProfiles& profiles, Rows& rows)
        {
            const auto maps = work / "out/data/maps";
            std::map<int, std::vector<Point>> locations, occupied;
            std::map<int, const tPlacement*> exterior;
            std::array<unsigned, 4> tiers{};
            for (auto& row : rows)
            {
                locations[row.key.dimension].push_back(row.pos);
                if (!row.key.dimension && row.key.tier == eTier::High)
                    exterior[row.key.entity] = &row;
                ++tiers[int(row.key.tier)];
            }
            auto rooms = RoomOrder(rows);
            std::stable_sort(rooms.begin(), rooms.end(),
                             [&](int a, int b) { return locations.at(a).size() > locations.at(b).size(); });
            std::map<int, int> areas{{0, 0}, {game.office, 2}};
            std::vector<int> order{0, game.office};
            for (int dim : rooms)
            {
                if (areas.contains(dim))
                    continue;
                auto& points = locations.at(dim);
                int chosen = -1;
                for (int area = 3; area < 128; ++area)
                {
                    if (area == 13 || (chosen >= 0 && occupied[area].size() >= occupied[chosen].size()))
                        continue;
                    bool available = true;
                    for (auto& a : points)
                        for (auto& b : occupied[area])
                            if (Distance(a, b) <= 1200)
                                available = false;
                    if (available)
                        chosen = area;
                }
                Require(chosen >= 0, "Insufficient SA interior areas");
                auto& used = occupied[chosen];
                used.insert(used.end(), points.begin(), points.end());
                areas[dim] = chosen;
                order.push_back(dim);
            }
            std::ostringstream shells, swaps;
            for (auto& row : rows)
                if (row.key.dimension && row.key.tier == eTier::High && exterior.contains(row.key.entity))
                {
                    const auto& shell = *exterior.at(row.key.entity);
                    shells << areas.at(row.key.dimension) << ' ' << shell.slot;
                    for (double v : shell.pos)
                        shells << ' ' << Decimal(v);
                    shells << '\n';
                }
            for (auto& room : game.rooms)
            {
                swaps << room.hash << ' ' << room.state << ' ' << areas.at(room.dimension);
                for (double v : room.center)
                    swaps << ' ' << Decimal(v);
                swaps << ' ' << Decimal(room.radius) << '\n';
            }
            Save(maps / "shells.tsv", shells.str());
            Save(maps / "rooms.tsv", swaps.str());
            script.WriteDoors(maps / "enex.tsv", areas);
            auto batches = AssignLods(rows);
            std::ostringstream info, list;
            info << "{\n  \"ipl\": [";
            int links = 0;
            std::vector<int> local(rows.size());
            for (size_t i = 0; i < batches.size(); ++i)
            {
                const auto name = i ? "city" + std::to_string(i) + ".ipl" : "city.ipl";
                info << (i ? "," : "") << "\n    \"" << name << "\"";
                list << name << '\n';
                std::string lines = "inst\n";
                const auto& batch = batches[i];
                for (size_t j = 0; j < batch.size(); ++j)
                {
                    const auto& row = rows[batch[j]];
                    local[batch[j]] = j;
                    if (row.parent >= 0)
                        ++links;
                    lines +=
                        Instance(row, areas.at(row.key.dimension), row.parent >= 0 ? local[row.parent] : -1, 8);
                }
                Save(maps / name, lines + "end\n");
            }
            Save(work / "input/placements.lst", list.str());
            const auto& c = profiles.counts;
            info << "\n  ],\n  \"placements\": " << rows.size()
                 << ",\n  \"classes\": {\n    \"building\": " << c[0] << ",\n    \"breakable_object\": " << c[1]
                 << ",\n    \"static_object\": " << c[2] << ",\n    \"object\": " << c[3]
                 << "\n  },\n  \"links\": " << links << ",\n  \"tiers\": {\n    \"high\": " << tiers[0]
                 << ",\n    \"superlod\": " << tiers[2] << ",\n    \"lod\": " << tiers[1]
                 << ",\n    \"underwater\": " << tiers[3] << "\n  },\n  \"areas\": {";
            for (auto dim : order)
                info << (dim ? "," : "") << "\n    \"" << dim << "\": " << areas.at(dim);
            info << "\n  },\n  \"swaps\": " << game.rooms.size() << ",\n  \"portals\": " << script.doors.size()
                 << ",\n  \"excluded\": []\n}";
            Save(maps / "index.json", info.str());
        }
    } // namespace

    void CViceWorld::Convert(CISOReader& disc, const fs::path& host, const fs::path& work,
                             const std::function<void()>& poll)
    {
        using namespace vice;
        const auto out = work / "out", data = out / "data", maps = data / "maps";
        tHost slots(host);
        CViceData game(disc);
        std::vector<CViceLevel> levels;
        for (int land = 1; land <= 3; ++land)
            levels.emplace_back(disc, game, land, poll);
        CViceScript script(disc, game, work / "input/script.txt");
        tBank base, city;
        CViceGeometry geometry(game);
        auto existing = Baxter(game, geometry, levels[1], script.spawn, slots, base, maps);
        Rows rows;
        auto add = [&](tVisual visual, const std::string& group)
        {
            if (visual.dff.empty())
                return;
            auto& row = visual.placement;
            const auto& name = row.name;
            if (auto it = city.indices.find(name); it != city.indices.end())
            {
                auto& model = city.models[it->second];
                Require(city.assets.at(name + ".dff") == visual.dff && model.source == row.key.model &&
                            model.hours == row.hours && model.distance == row.distance,
                        "Ambiguous VCS map geometry " + name);
                model.flags |= visual.model.flags;
                row.slot = model.slot;
            }
            else
                city.Add(visual, group, slots.Slot(visual.variant), false);
            rows.push_back(std::move(row));
        };
        const std::string names[] = {"vcsbeach", "vcsmainla", "vcsmall"};
        for (int land = 1; land <= 3; ++land)
            for (auto& [key, group] : game.groups)
            {
                if (group.land != land)
                    continue;
                poll();
                if (auto it = existing.find({key.entity, key.model});
                    key.tier == eTier::High && it != existing.end())
                {
                    rows.push_back(it->second);
                    rows.back().key = key;
                }
                else
                    add(geometry.Make(key, group, &levels[land - 1]), names[land - 1]);
            }
        levels.clear();
        // The resident prop pool does not carry a level index. Match it to the
        // separate MALL.LVZ using the extents of that bank's own placements.
        std::vector<Point> mallPositions;
        for (const auto& row : rows)
            if (row.key.dimension == Mall)
                mallPositions.push_back(row.pos);
        const auto mallBounds = leeds::Bounds(mallPositions);
        for (auto& [entity, record] : game.entities)
        {
            if (game.represented.contains(entity))
                continue;
            poll();
            auto& matrix = record.matrix;
            bool mall = true;
            for (unsigned j = 0; j < 3; ++j)
                mall &= matrix[12 + j] >= mallBounds.low[j] && matrix[12 + j] <= mallBounds.high[j];
            add(geometry.Stream({mall ? Mall : 0, entity, record.model, eTier::High}, matrix), "vcsprops");
        }
        for (auto& item : script.furniture)
        {
            poll();
            auto prop = geometry.Stream({item.dimension, item.entity, item.model, eTier::High}, item.matrix);
            Require(!prop.dff.empty(), "Missing VCS store prop");
            prop.placement.root = 1297;
            prop.placement.health = item.health;
            add(std::move(prop), "vcsshops");
        }
        const auto doors = Garages(game, script, rows, city);
        tProfiles profiles{{}, {}, {}, slots, game.data};
        for (auto& row : rows)
            profiles.Add(row, doors.contains(row.name));
        WriteIndex(work, game, script, profiles, rows);
        city.Pack();
        city.Write(out, "city", poll);

        for (int slot = 19081; slot <= 19084; ++slot)
        {
            auto name = "office" + std::to_string(slot);
            base.models.push_back({-1, slot, name, name, 100, 100, 0x200000, {-1, -1}});
        }
        std::set<int> mapped;
        for (auto& model : city.models)
            if (model.name == "vcw" + std::to_string(model.source))
                mapped.insert(model.source);
        constexpr Matrix identity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        std::ostringstream objects;
        const auto start = profiles.order.size();
        for (auto& [label, id] : script.Objects(disc, game, mapped))
        {
            poll();
            auto object = geometry.Stream({0, -1, id, eTier::High}, identity, true);
            auto& model = object.model;
            Require(!object.dff.empty(), "Missing VCS script object " + label);
            model.slot = slots.Slot(false, true);
            objects << label << ' ' << model.slot << ' ' << id << '\n';
            if (!object.textures.required.empty())
            {
                model.txd = model.name;
                Bytes txd;
                Number(txd, object.textures.required.size(), 2);
                Number(txd, 2, 2);
                txd = Chunk(1, txd);
                for (auto& [name, texture] : object.textures.required)
                    Append(txd, *texture);
                Append(txd, Chunk(3, {}));
                base.assets[model.name + ".txd"] = Chunk(22, txd);
            }
            base.assets[model.name + ".dff"] = std::move(object.dff);
            Append(base.assets.at("bxbase.col"), object.col);
            base.models.push_back(model);
            profiles.Add(object.placement, false, true);
        }
        std::sort(profiles.order.begin() + start, profiles.order.end());
        profiles.Write(data / "object.dat");
        Save(data / "objects.tsv", objects.str());
        for (int i = 0; i < 64; ++i)
            base.assets["nodes" + std::to_string(i) + ".dat"] = Bytes(20);
        base.Write(out, "baxter", poll);
    }
} // namespace stories::install
