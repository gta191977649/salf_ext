#include "Installer/LibertyWorld.h"
#include "Installer/LibertyCollision.h"
#include "Installer/LibertyLevel.h"
#include "Installer/BuildingConverter.h"
#include "Installer/ImgArchive.h"
#include "Installer/PackageTables.h"
#include "Installer/TextureConverter.h"
#include "Installer/VehicleColours.h"
#include "Scripts/ScriptImage.h"
#include <unordered_map>

namespace stories::install
{
    std::string LibertyObjectProfile(View game, u32 ptr, u32 flags, bool garage)
    {
        auto index = int16_t(Word(game, ptr + 26));
        if (index == -1)
            return {};
        const auto table = Word(game, 116);
        Require(index >= 0 && table >= 32 && table <= game.size() && u32(index) < (game.size() - table) / 32,
                "Bad LCS object index");
        const auto p = table + index * 32;
        std::array<double, 7> fields;
        for (u32 i = 0; i < 7; ++i)
        {
            fields[i] = std::bit_cast<float>(Word(game, p + 4 * i));
            Require(std::isfinite(fields[i]), "Invalid LCS physics value");
        }
        const auto mass = fields[0];
        int damage = game[p + 28], response = game[p + 29], camera = game[p + 30];
        Require(mass > 0 && fields[1] > 0 && fields[4] > 0 && response <= 4 && camera <= 1,
                "Bad LCS object physics");
        if (garage)
        {
            Require(mass >= 99999 && !damage, "Destructible LCS garage");
            response = 4;
            camera = 1;
        }
        else if (mass >= 99999 && !damage)
            return {};
        constexpr int effects[] = {0, 1, 3, 20, 50, 60, 70, 80, 100};
        Require(std::ranges::find(effects, damage) != std::end(effects), "Unknown LCS damage effect");
        // SA effect 1 requires a real damaged atomic. Use smash for Leeds debris effects.
        const int effect = damage == 1 && (flags & 4096) ? 1 : damage ? 20 : 0;
        fields[4] = .8 * mass / fields[4];
        std::ostringstream profile;
        profile << std::setprecision(8);
        for (auto x : fields)
            profile << x << ' ';
        profile << effect << ' ' << response << ' ' << camera << " 0 0 0 0 0 none 100 0 0 0.1 0.07 0 1";
        return profile.str();
    }

    namespace liberty
    {
        using namespace leeds;
        namespace
        {
            // SA drops collision above 300 at the maximum 1.8 view multiplier.
            constexpr int PhysicalDistance = 166;
            constexpr int TwoSided = 0x200000;
            constexpr int PassFlags[] = {0, 0, 1, 0, 68, 76, 4};

            u32 ModelFlags(View game, u32 p, bool atomic)
            {
                const auto word = Word(game, p + 52), raw = word >> 16;
                u32 flags = TwoSided;
                constexpr u32 masks[][2] = {{4, 1},      {64, 4},     {128, 8},     {1024, 64},
                                            {2048, 128}, {8192, 512}, {16384, 1024}};
                for (auto [mask, flag] : masks)
                    if (raw & mask)
                        flags |= flag;
                if (atomic && (raw & 3))
                {
                    Require((raw & 3) < (word & 255), "Bad LCS damage index");
                    flags |= 4096;
                }
                return flags;
            }

            Point Center(const Matrix& m)
            {
                return {std::floor(m[12] / 64) * 64 + 32, std::floor(m[13] / 64) * 64 + 32, 0};
            }

            struct tRegionData
            {
                tRegion region;
                std::unique_ptr<CLibertyLevel> level;
                std::vector<std::pair<u32, Matrix>> entities;
            };
            using Regions = std::array<tRegionData, 4>;

            void LodPartners(CISOReader& disc, Regions& regions)
            {
                using Key = std::tuple<std::string, u32, u32, u32>;
                std::map<Key, tInstance*> rows;
                for (auto& data : regions)
                    for (auto& r : data.region.instances)
                        if (r.slot < 0 && r.layer)
                            rows.emplace(Key{data.region.name, r.layer, r.id, r.resource}, &r);
                auto raw = ExtractLibertyLods(disc);
                std::istringstream stream(std::string(raw.begin(), raw.end()));
                int token = 0;
                for (std::string line; std::getline(stream, line);)
                {
                    std::istringstream input(line);
                    std::string name;
                    input >> name;
                    u32 layer, id, rid;
                    if (name == "draw")
                    {
                        Require(bool(input >> name >> layer >> id >> rid), "Bad LCS observer key");
                        auto& mask = rows.at({name, layer, id, rid})->mask;
                        for (u32 cell; input >> cell;)
                            mask.set(cell);
                        Require(mask.any(), "Empty LCS visibility mask");
                    }
                    else
                    {
                        u32 other, resource;
                        Require(bool(input >> layer >> id >> rid >> other >> resource), "Bad LCS LOD records");
                        auto& detail = rows.at({name, layer, id, rid})->lod;
                        auto& distant = rows.at({name, layer, other, resource})->lod;
                        Require(!detail && !distant, "Ambiguous LCS sector LOD");
                        detail = ++token;
                        distant = -token;
                    }
                }
            }

            void SharedDraws(Regions& regions, const std::function<void()>& poll)
            {
                // SA mounts all four banks together. Compare actual geometry and
                // raster data since the resource indices are local to a bank.
                struct tCopy
                {
                    tRegion* region;
                    tInstance* row;
                    int priority;
                };
                using Key = std::tuple<u32, Window, std::array<double, 9>, std::string>;
                std::map<Key, std::vector<std::vector<tCopy>>> candidates;
                for (auto& entry : regions)
                {
                    auto& region = entry.region;
                    std::set<Point> physical;
                    for (auto& [id, m] : entry.entities)
                        physical.insert(Center(m));
                    std::map<Point, unsigned> layers;
                    for (auto& row : region.instances)
                        if (!row.swap && !row.hours)
                            layers[Center(row.matrix)] |= 1u << row.layer;
                    std::map<u32, std::string> meshes;
                    for (auto& row : region.instances)
                    {
                        if (!row.layer)
                            continue;
                        auto& hash = meshes[row.resource];
                        if (hash.empty())
                        {
                            if (meshes.size() % 64 == 1)
                                poll();
                            hash = entry.level->Signature(row.resource);
                        }
                        auto& m = row.matrix;
                        std::array<double, 9> axes;
                        for (int i = 0; i < 9; ++i)
                            axes[i] = m[4 * (i / 3) + i % 3];
                        auto& clusters = candidates[{row.layer, row.hours, axes, hash}];
                        auto cluster = std::find_if(clusters.begin(), clusters.end(),
                                                    [&](auto& group)
                                                    {
                                                        const auto& p = group.front().row->matrix;
                                                        return std::hypot(m[12] - p[12], m[13] - p[13],
                                                                          m[14] - p[14]) < 1. / 4096;
                                                    });
                        const auto center = Center(m);
                        const auto bits = layers[center];
                        const int priority =
                            4 * ((bits & 10) == 10) + 2 * physical.contains(center) + bool(bits & 8);
                        (cluster == clusters.end() ? clusters.emplace_back() : *cluster)
                            .push_back({&region, &row, priority});
                    }
                }
                for (auto& [key, clusters] : candidates)
                    for (auto& cluster : clusters)
                    {
                        std::map<Window, tCopy*> owners;
                        bool shared = false;
                        for (auto& item : cluster)
                        {
                            shared |= item.region != cluster.front().region;
                            auto& owner = owners[item.row->swap];
                            if (!owner || item.priority > owner->priority)
                                owner = &item;
                        }
                        const bool tagged = shared && owners.size() > 1;
                        for (auto& item : cluster)
                        {
                            auto& row = *item.row;
                            auto& owner = *owners.at(row.swap);
                            if (tagged && !row.swap)
                                row.duplicate = true;
                            else if (item.region != owner.region)
                            {
                                row.duplicate = true;
                                if (row.slot < 0 && owner.row->slot < 0)
                                    owner.row->mask |= row.mask & ~owner.region->coverage;
                            }
                        }
                    }
            }

            struct tBinding
            {
                u32 layer;
                Pair group;
                Window hours;
                int lod;
                auto operator<=>(const tBinding&) const = default;
            };
            struct tBatch
            {
                tBinding binding;
                tMesh mesh;
                tTextureGroup textures;
                std::vector<std::array<int, 4>> samplers;
                CLibertyCollision physics;
                bool paired = false;
            };

            using Triangle = std::array<std::array<double, 2>, 3>;
            bool Overlaps(const Triangle& a, const Triangle& b)
            {
                // Separating axes of both triangles, excluding edge-only contacts.
                for (const auto* triangle : {&a, &b})
                    for (int i = 0; i < 3; ++i)
                    {
                        auto [x, y] = (*triangle)[i];
                        auto [u, v] = (*triangle)[(i + 2) % 3];
                        const auto dx = y - v, dy = u - x;
                        auto range = [&](const Triangle& tri)
                        {
                            std::array<double, 3> p;
                            for (int j = 0; j < 3; ++j)
                                p[j] = tri[j][0] * dx + tri[j][1] * dy;
                            return std::ranges::minmax(p);
                        };
                        auto [l, h] = range(a);
                        auto [low, high] = range(b);
                        if (std::min(h, high) - std::max(l, low) <= .001 * std::hypot(dx, dy))
                            return false;
                    }
                return true;
            }

            void PairFaces(const std::vector<tBatch*>& layers)
            {
                if (!std::ranges::any_of(layers, [](auto b) { return b->binding.layer == 6; }))
                    return;
                struct tPlane
                {
                    tBatch* batch;
                    u32 index;
                    Point normal, pivot;
                    bool side;
                    Triangle projected;
                    std::array<double, 2> low, high;
                };
                std::map<Point, std::vector<tPlane>> sheets;
                std::map<tBatch*, std::map<u32, bool>> matched;
                for (auto batch : layers)
                {
                    auto& mesh = batch->mesh;
                    for (u32 i = 0; i < mesh.faces.size(); ++i)
                    {
                        auto [a, b, c, m] = mesh.faces[i];
                        const std::array<Point, 3> tri = {mesh.vertices[a].pos, mesh.vertices[b].pos,
                                                          mesh.vertices[c].pos};
                        auto p = tri[0], d = tri[1], e = tri[2];
                        for (int j = 0; j < 3; ++j)
                        {
                            d[j] -= p[j];
                            e[j] -= p[j];
                        }
                        Point n = {d[1] * e[2] - d[2] * e[1], d[2] * e[0] - d[0] * e[2],
                                   d[0] * e[1] - d[1] * e[0]};
                        const auto length = std::hypot(n[0], n[1], n[2]);
                        if (length < 1e-6)
                            continue;
                        int axis = 0;
                        for (int k = 1; k < 3; ++k)
                            if (std::abs(n[k]) > std::abs(n[axis]))
                                axis = k;
                        tPlane plane{batch, i, {}, p, n[axis] > 0};
                        Point slope;
                        for (int k = 0; k < 3; ++k)
                        {
                            slope[k] = Round(n[k] / n[axis], 3);
                            plane.normal[k] = n[k] / length;
                            if (k == axis)
                                continue;
                            auto j = k - (k > axis);
                            for (int r = 0; r < 3; ++r)
                                plane.projected[r][j] = tri[r][k];
                            plane.low[j] = std::min({tri[0][k], tri[1][k], tri[2][k]});
                            plane.high[j] = std::max({tri[0][k], tri[1][k], tri[2][k]});
                        }
                        auto& bucket = sheets[slope];
                        if (batch->binding.layer == 6)
                            for (const auto& other : bucket)
                            {
                                bool same = other.side == plane.side;
                                if (other.batch->binding.layer == 6 && same)
                                    continue;
                                bool overlap = true;
                                for (int j = 0; j < 2; ++j)
                                    overlap &= std::min(plane.high[j], other.high[j]) -
                                                   std::max(plane.low[j], other.low[j]) >
                                               .001;
                                if (!overlap)
                                    continue;
                                for (auto v : tri)
                                {
                                    double distance = 0;
                                    for (unsigned j = 0; j < 3; ++j)
                                        distance += (v[j] - other.pivot[j]) * other.normal[j];
                                    if (std::abs(distance) > .001)
                                        overlap = false;
                                }
                                if (overlap && Overlaps(plane.projected, other.projected))
                                {
                                    matched[batch][i] = same;
                                    matched[other.batch].try_emplace(other.index, false);
                                }
                            }
                        bucket.push_back(plane);
                    }
                }
                // Culling is per atomic. Keep reverse winding on unrelated surfaces.
                for (auto& [batch, faces] : matched)
                {
                    batch->paired = true;
                    auto& list = batch->mesh.faces;
                    const u32 count = list.size();
                    for (u32 i = 0; i < count; ++i)
                    {
                        auto reverse = list[i];
                        std::swap(reverse.b, reverse.c);
                        if (!faces.contains(i))
                            list.push_back(reverse);
                        else if (faces.at(i))
                            list[i] = reverse;
                    }
                }
            }

            struct tDefinition
            {
                u32 id;
                std::string name, txd;
                int distance;
                u32 flags;
                Window hours;
            };
            struct tWorld
            {
                std::map<u32, Bytes> objects;
                std::vector<tDefinition> definitions;
                std::vector<std::string> instances;
                std::map<int, std::string> partners;
                std::vector<int> links;
                std::unordered_map<Mask, u32> visibility;
                std::ostringstream bindings, samplers, sectors;
                Assets members;
                Bytes collision;
                u32 next = 19999, limit = 10000;
            };

            void LoadObjects(tWorld& city, const fs::path& bank)
            {
                for (auto file : {"city.col", "resident.col"})
                {
                    auto data = SmallFile(bank / file);
                    for (u32 at = 0; at < data.size();)
                    {
                        const auto size = Word(data, at + 4);
                        Require(size >= 112 && size <= data.size() - at - 8 && NameAt(data, at, 4) == "COL3",
                                "Invalid LCS collision bank");
                        auto name = NameAt(data, at + 8, 22);
                        Require(name.starts_with("lco") || name.starts_with("lcm"), "Bad LCS collision name");
                        city.objects[std::stoul(name.substr(3))] =
                            Bytes(data.begin() + at, data.begin() + at + 8 + size);
                        at += 8 + size;
                    }
                }
            }

            void Buildings(tWorld& city, Regions& regions, CISOReader& disc, const fs::path& bank,
                           const std::map<u32, bool>& props)
            {
                const auto game = disc.GameData();
                const auto& profile = GetStoryProfile(eStory::LCS);
                auto layout = scm::ReadLayout(disc.Read(disc.Find(profile.script)), profile);
                std::set<u32> keys, buildings;
                for (u32 i = 1; i < layout.modelNames.size(); ++i)
                    keys.insert(ModelKey(layout.modelNames[i]));
                const auto table = Word(game, 60), count = Word(game, 56);
                for (u32 slot = 0; slot < count; ++slot)
                {
                    const auto p = Word(game, table + slot * 4);
                    if (!p)
                        continue;
                    Require(p <= game.size() && game.size() - p >= 20, "Missing LCS model");
                    const auto key = Word(game, p + 8);
                    if ((game[p + 16] != 1 && game[p + 16] != 3) || !keys.contains(key))
                        continue;
                    buildings.insert(slot);
                    auto name = "lcp" + std::to_string(slot);
                    tBounds bounds{{}, {}, {}, .01};
                    if (city.objects.contains(slot))
                    {
                        auto& col = city.objects.at(slot);
                        bounds = CollisionBounds(col);
                        Append(city.collision, RenameCollision(col, name));
                    }
                    else
                        Append(city.collision, CLibertyCollision().Encode(name, bounds, false));
                    city.members.emplace_back(name + ".dff", tMesh().Dff(name, bounds));
                    city.definitions.push_back(
                        {10000 + slot, name, "generic", PhysicalDistance, ModelFlags(game, p, false)});
                    city.limit = 10000 + slot;
                    city.bindings << "building " << slot << ' ' << std::hex << std::setw(8) << std::setfill('0')
                                  << key << std::dec << ' ' << 10000 + slot << '\n';
                }
                std::ifstream input(bank / "entities.tsv");
                std::string line;
                std::getline(input, line);
                u32 dummies = 0;
                while (std::getline(input, line))
                {
                    std::istringstream row(line);
                    u32 pool, slot, model, region, area;
                    Require(bool(row >> pool >> slot >> model >> region >> area), "Invalid LCS entity");
                    if (area)
                        continue;
                    Matrix m;
                    for (auto& v : m)
                        Require(bool(row >> v), "Invalid LCS entity matrix");
                    if (pool == 2 || buildings.contains(model))
                    {
                        if (pool == 2)
                            dummies += props.at(model);
                        auto name = std::string(pool == 2 ? "lcm" : "lcp") + std::to_string(model);
                        city.instances.push_back(std::to_string((pool == 2 ? 5000 : 10000) + model) + ", " + name +
                                                 ", 0, " + Placement(m, ", ") + ", -1");
                    }
                    else if (city.objects.contains(model))
                    {
                        Require(region <= regions.size(), "Unknown LCS physical region");
                        regions[std::max(1u, region) - 1].entities.emplace_back(model, m);
                    }
                }
                Require(input.eof() && dummies && dummies < 2450 && !buildings.empty(),
                        "LCS building or dummy capacity");
            }

            struct tSource
            {
                const tInstance* row;
                int selector;
            };
            struct tCell
            {
                std::map<tBinding, std::vector<tSource>> visual;
                CLibertyCollision physics;
                bool sourceOrigin = false;
            };

            std::map<Point, tCell> Cells(tWorld& city, const tRegionData& data)
            {
                std::map<Point, tCell> cells;
                std::vector<Point> anchors;
                std::set<Point> seen;
                auto anchor = [&](const Point& point)
                {
                    if (seen.insert(point).second)
                        anchors.push_back(point);
                };
                for (const auto& row : data.region.instances)
                {
                    if (!row.layer)
                        continue;
                    const auto center = Center(row.matrix);
                    const auto fixed = !row.swap && !row.hours;
                    if (row.layer == 3 && fixed)
                        anchor(center);
                    if (row.duplicate)
                        continue;
                    const auto lod = fixed ? row.lod : 0;
                    int selector = 0;
                    if (row.slot < 0 && !lod)
                    {
                        Require(row.mask.any(), "Missing LCS exterior visibility");
                        selector = city.visibility.try_emplace(row.mask, city.visibility.size() + 1).first->second;
                    }
                    auto& group = cells[center].visual[{row.layer, row.swap.value_or(Pair{}), row.hours, lod}];
                    group.push_back({&row, selector});
                }
                for (auto& [model, m] : data.entities)
                {
                    const auto& col = city.objects.at(model);
                    auto point = Center(m);
                    if (!seen.contains(point))
                    {
                        // Keep the first equally near anchor, in original sector order.
                        double best = 101;
                        auto origin = point;
                        for (const auto& p : anchors)
                        {
                            auto dist = std::hypot(p[0] - origin[0], p[1] - origin[1], p[2] - origin[2]);
                            if (dist < best && dist <= 100)
                            {
                                best = dist;
                                point = p;
                            }
                        }
                    }
                    const bool large = CollisionBounds(col).radius > 180;
                    if (large)
                        point = {m[12], m[13], m[14]};
                    anchor(point);
                    auto [cell, inserted] = cells.try_emplace(point);
                    if (inserted)
                        cell->second.sourceOrigin = large;
                    cell->second.physics.Add(col, m, point);
                }
                return cells;
            }

            std::vector<tBatch> Batches(tRegionData& data, const Point& center, const tCell& cell)
            {
                std::vector<tBatch> result;
                auto& level = *data.level;
                for (auto& [binding, sources] : cell.visual)
                {
                    tBatch batch{binding};
                    std::map<std::tuple<u32, int, int>, u32> materials;
                    std::set<u32> used;
                    auto flush = [&]()
                    {
                        if (!batch.mesh.faces.empty())
                            result.push_back(std::move(batch));
                        batch = tBatch{binding};
                        materials.clear();
                        used.clear();
                    };
                    for (auto [row, selector] : sources)
                        for (auto& strip : level.Mesh(row->resource))
                        {
                            auto& mesh = batch.mesh;
                            const auto& texture = level.Texture(strip.texture, data.region.name, true);
                            if (!mesh.vertices.empty() && (mesh.vertices.size() + strip.vertices.size() > 20000 ||
                                                           (!used.contains(strip.texture) && used.size() >= 48)))
                                flush();
                            if (used.insert(strip.texture).second)
                                batch.textures.required.emplace_back(texture.name, &texture.native);
                            // TEX1.K and observer masks may differ even on a shared raster.
                            auto [it, added] = materials.emplace(std::tuple{strip.texture, strip.bias, selector},
                                                                 materials.size());
                            if (added)
                            {
                                mesh.materials.emplace_back(texture.name, texture.maximum ? 6 : 2);
                                batch.samplers.push_back({strip.bias, texture.maximum, texture.clamp, selector});
                            }
                            const auto start = mesh.vertices.size();
                            for (auto& v : strip.vertices)
                            {
                                v.pos = Local(v.pos, row->matrix, center);
                                mesh.vertices.push_back(v);
                            }
                            for (u32 i = start + 2; i < mesh.vertices.size(); ++i)
                            {
                                auto a = i - 2, b = i - 1, c = i;
                                if ((i - start) & 1)
                                    std::swap(b, c);
                                const auto& vertices = mesh.vertices;
                                if (vertices[a].pos != vertices[b].pos && vertices[b].pos != vertices[c].pos &&
                                    vertices[c].pos != vertices[a].pos)
                                    mesh.faces.push_back({a, b, c, it->second});
                            }
                        }
                    flush();
                }
                for (auto& part : cell.physics.Parts())
                {
                    tBatch batch{{3, {}, {}, 0}};
                    batch.physics = std::move(part);
                    result.push_back(std::move(batch));
                }
                std::stable_sort(result.begin(), result.end(),
                                 [](auto& a, auto& b) { return a.binding < b.binding; });
                std::map<std::pair<Pair, Window>, std::vector<tBatch*>> layers;
                for (auto& batch : result)
                {
                    const auto& b = batch.binding;
                    if (b.lod >= 0 && (b.layer == 3 || b.layer == 6) && !batch.mesh.faces.empty())
                        layers[{b.group, b.hours}].push_back(&batch);
                }
                for (auto& [key, group] : layers)
                    PairFaces(group);
                return result;
            }

            void PackRegion(tWorld& city, tRegionData& data, const std::function<void()>& poll)
            {
                std::map<std::string, std::vector<tTextureGroup>> groups;
                auto& entries = groups["lcb" + data.region.name];
                auto first = city.definitions.size();
                for (const auto& [center, cell] : Cells(city, data))
                {
                    poll();
                    for (auto& batch : Batches(data, center, cell))
                    {
                        const auto& [layer, group, hours, lod] = batch.binding;
                        const auto slot = city.next--;
                        Require(slot > city.limit, "LCS model ID overlap");
                        const auto name = "lcb" + std::to_string(slot);
                        if (group[0])
                            city.bindings << "swap " << group[0] << ' ' << group[1] << ' ' << slot << '\n';
                        const auto physical = batch.mesh.faces.empty();
                        const auto bounds = physical ? batch.physics.Bounds() : batch.mesh.Bounds();
                        if (!batch.samplers.empty())
                        {
                            city.samplers << name;
                            city.sectors << name;
                            for (auto [bias, maximum, clamp, id] : batch.samplers)
                            {
                                city.samplers << '\t' << bias << ' ' << maximum << ' ' << clamp;
                                city.sectors << '\t' << id;
                            }
                            city.samplers << '\n';
                            city.sectors << '\n';
                        }
                        city.members.emplace_back(name + ".dff", batch.mesh.Dff(name, bounds));
                        Append(city.collision, batch.physics.Encode(name, bounds));
                        const u32 flags = PassFlags[layer] | (batch.paired ? 0 : TwoSided);
                        city.definitions.push_back(
                            {slot, name, {}, physical || lod > 0 ? PhysicalDistance : 330, flags, hours});
                        entries.push_back(std::move(batch.textures));
                        std::string row = std::to_string(slot) + ", " + name + ", " + (group[0] ? "13" : "0");
                        for (auto x : center)
                            row +=
                                ", " + (cell.sourceOrigin ? CPackageTables::Decimal(x) : std::to_string(int(x)));
                        row += ", 0, 0, 0, 1, ";
                        if (lod)
                        {
                            Require(!physical && city.partners.emplace(lod, row).second, "Split LCS sector LOD");
                            if (lod > 0)
                                city.links.push_back(lod);
                        }
                        else
                            city.instances.push_back(row + "-1");
                    }
                }
                for (auto& [name, bytes] : PackTextures(groups))
                    city.members.emplace_back(name, std::move(bytes));
                for (auto& group : entries)
                    city.definitions[first++].txd = group.name;
                data.level.reset();
            }

            void PublishWorld(tWorld& city, const fs::path& runtime)
            {
                std::vector<std::string> pairs;
                Require(city.links.size() * 2 == city.partners.size(), "Unpaired LCS sector LOD");
                for (auto token : city.links)
                {
                    const auto parent = pairs.size() % 1000;
                    pairs.push_back(city.partners.at(-token) + "-1");
                    pairs.push_back(city.partners.at(token) + std::to_string(parent));
                }
                city.instances.insert(city.instances.begin(), pairs.begin(), pairs.end());
                Require(!city.instances.empty() && city.instances.size() < 12000, "LCS building pool capacity");
                std::string ordinary = "objs\n", timed = "tobj\n";
                std::set<u32> defined;
                for (const auto& d : city.definitions)
                {
                    Require(defined.insert(d.id).second, "Duplicate LCS world slot");
                    auto& text = d.hours ? timed : ordinary;
                    text += std::to_string(d.id) + ", " + d.name + ", " + d.txd + ", " +
                            std::to_string(d.distance) + ", " + std::to_string(d.flags);
                    if (d.hours)
                        for (auto v : *d.hours)
                            text += ", " + std::to_string(v);
                    text += "\n";
                }
                for (const auto& row : city.instances)
                    Require(defined.contains(std::stoul(row)), "Unbound LCS placement");
                const auto maps = runtime / "data/maps";
                Write(maps / "lcworld.ide", ordinary + "end\n" + timed + "end\n");
                Write(maps / "bindings.tsv", city.bindings.str());
                Write(maps / "samplers.tsv", city.samplers.str());
                std::vector<std::string> masks(city.visibility.size());
                for (const auto& [mask, id] : city.visibility)
                    masks[id - 1] = mask.to_string();
                std::string text = std::to_string(masks.size()) + "\n";
                for (auto& mask : masks)
                    text += mask + "\n";
                Write(maps / "sectors.tsv", text + city.sectors.str());
                std::string list =
                    "IMG UPDATE\\GTALCS\\MODELS\\GTA3.IMG\nIMG UPDATE\\GTALCS\\MODELS\\LCWORLD.IMG\n"
                    "IMG UPDATE\\GTALCS\\MODELS\\RADAR.IMG\nIDE UPDATE\\GTALCS\\DATA\\MAPS\\LCWORLD.IDE\n";
                Pages(runtime, "lc", city.instances, 1000, list);
                Write(runtime / "data/lcworld.dat", list);
                // SA requests its path sectors even when using the original LCS path graph.
                for (int i = 0; i < 64; ++i)
                    city.members.emplace_back("nodes" + std::to_string(i) + ".dat", Bytes(20));
                city.members.emplace_back("lcworld.col", std::move(city.collision));
                std::sort(city.members.begin(), city.members.end(),
                          [](const auto& a, const auto& b) { return a.first < b.first; });
                WriteArchive(runtime / "models/lcworld.img", city.members);
            }
        } // namespace
    } // namespace liberty

    void ConvertLibertyWorld(CISOReader& disc, const fs::path& decoder, const fs::path& models,
                             const std::function<void(unsigned, const std::string&)>& report)
    {
        using namespace liberty;
        const auto bank = decoder / "physics", world = decoder / "world", runtime = decoder / "runtime17";
        for (auto dir : {world, runtime})
        {
            Directories(dir.parent_path(), dir.filename() / "data/maps");
            Directories(dir, "models");
        }
        Directories(runtime, "data/paths");
        auto copy = [&](const std::string& file, const fs::path& dir)
        {
            Safe(dir / file);
            fs::copy_file(bank / file, dir / file, fs::copy_options::overwrite_existing);
        };
        for (auto file : {"city.col", "entities.tsv", "collisions.tsv"})
            copy(file, world / "data/maps");
        copy("ferry.dat", runtime / "data/maps");
        copy("pedgrp.dat", runtime / "data/paths");
        const auto game = disc.GameData();
        tWorld city;
        LoadObjects(city, bank);
        std::ifstream roster(models / ".install/roster.tsv");
        std::string line, profiles;
        std::getline(roster, line);
        std::set<std::string> profileTypes;
        std::map<u32, bool> props;
        std::vector<tDefinition> objects;
        while (std::getline(roster, line))
        {
            std::istringstream input(line);
            std::array<std::string, 8> fields;
            for (auto& f : fields)
                Require(bool(std::getline(input, f, '\t')), "Invalid LCS roster");
            if (fields[0] != "mdl" || (fields[3] != "object" && fields[3] != "weapon"))
                continue;
            const u32 slot = std::stoul(fields[1]);
            Require(slot < 5000 && slot < Word(game, 56) && std::stoi(fields[5]) >= 0, "Invalid LCS stream slot");
            const auto name = "lcm" + std::to_string(slot);
            tDefinition d{5000 + slot, name, "lct" + fields[5], 180, 0};
            if (fields[3] == "object")
            {
                const auto p = Word(game, Word(game, 60) + 4 * slot);
                d.flags = ModelFlags(game, p, true);
                d.distance =
                    std::clamp(int(std::ceil(std::bit_cast<float>(Word(game, p + 40)))), 4, PhysicalDistance);
                auto profile = LibertyObjectProfile(game, p, d.flags, false);
                props.emplace(slot, !profile.empty());
                profileTypes.insert(profile);
                if (!profile.empty())
                    profiles += name + " " + profile + "\n";
            }
            objects.push_back(d);
        }
        Require(roster.eof() && profileTypes.size() < 150 && !props.empty(), "Invalid LCS object profiles");
        Write(runtime / "data/object.dat", profiles + "*\n");

        Regions regions{};
        Buildings(city, regions, disc, bank, props);
        std::string images, definitions, pages;
        int id = 19999;
        unsigned percent = 32;
        u32 i = 0;
        for (std::string name : {"indust", "commer", "suburb", "underg"})
        {
            auto& entry = regions[i++];
            entry.region.name = name;
            auto poll = [&] { report(percent, "Converting LCS region " + name); };
            poll();
            entry.level = std::make_unique<CLibertyLevel>(disc, entry.region);
            entry.level->Export(entry.region, world, id, pages, poll);
            percent += 5;
            for (auto& c : name)
                c = char(std::toupper(c));
            images += "IMG UPDATE\\GTALCS\\MODELS\\" + name + ".IMG\n";
            definitions += "IDE UPDATE\\GTALCS\\DATA\\MAPS\\" + name + ".IDE\n";
        }
        Write(world / "data/city.dat", images + definitions + pages);
        report(percent, "Reading LCS sector LODs");
        LodPartners(disc, regions);
        SharedDraws(regions, [&] { report(percent, "Resolving shared LCS sectors"); });
        for (auto& entry : regions)
        {
            percent += 5;
            PackRegion(city, entry,
                       [&] { report(percent, "Packing LCS streaming cells for " + entry.region.name); });
        }
        report(76, "Packing LCS world archive");
        CImgArchive archive(models / "models/gta3.img");
        for (auto& d : objects)
        {
            const auto slot = d.id - 5000;
            if (city.objects.contains(slot))
                Append(city.collision, RenameCollision(city.objects.at(slot), d.name));
            else
                Append(city.collision,
                       CLibertyCollision().Encode(d.name, ModelBounds(archive.ReadModel(d.name + ".dff")), false));
            city.definitions.push_back(std::move(d));
        }
        PublishWorld(city, runtime);
    }
} // namespace stories::install
