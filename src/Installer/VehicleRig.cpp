#include "Installer/VehicleRig.h"
#include "Installer/RwSection.h"
#include "Installer/TextureConverter.h"
#include "Installer/Installer.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cctype>

namespace stories::install
{
    namespace
    {
        using Point = CVehicleRig::Point;
        Bytes Copy(View data)
        {
            return {data.begin(), data.end()};
        }
        void Set(Bytes& data, u32 pos, u32 value)
        {
            Require(pos + 4ull <= data.size(), "Invalid vehicle field");
            memcpy(data.data() + pos, &value, 4);
        }
        double Real(View data, u32 pos)
        {
            auto value = std::bit_cast<float>(Word(data, pos));
            Require(std::isfinite(value), "Invalid vehicle coordinate");
            return value;
        }
        void Float(Bytes& data, double value)
        {
            Number(data, std::bit_cast<u32>(float(value)));
        }
        Point Vector(View data, u32 pos)
        {
            return {Real(data, pos), Real(data, pos + 4), Real(data, pos + 8)};
        }
        void PutPoint(Bytes& data, const Point& v)
        {
            for (auto x : v)
                Float(data, x);
        }
        Bytes Matrix(const Point& position, u32 parent)
        {
            Bytes frame;
            for (unsigned j = 0; j < 9; ++j)
                Float(frame, j % 4 == 0 ? 1 : 0);
            PutPoint(frame, position);
            Number(frame, parent);
            Number(frame, 0);
            return frame;
        }
        const std::array<std::string, 4> wheels{"wheel_rf", "wheel_lf", "wheel_rb", "wheel_lb"};
    } // namespace

    CVehicleRig::CVehicleRig(View data)
    {
        Require(Word(data, 0) == 16 && Word(data, 4) <= data.size() - 12, "Bad vehicle clump");
        const auto top = tRwSection::Read(data.subspan(12, Word(data, 4)));
        Require(top.size() >= 4 && top[0].type == 1 && top[1].type == 14 && top[2].type == 26 &&
                    top.back().type == 3,
                "Invalid vehicle hierarchy");
        const auto frames = tRwSection::Read(top[1].body);
        const auto records = frames.at(0).body;
        const u32 count = Word(records, 0);
        Require(count && count + 1ull == frames.size() && records.size() == 4 + count * 56ull,
                "Invalid vehicle frame count");
        for (u32 i = 0; i < count; i++)
        {
            std::string name;
            for (const auto& tag : tRwSection::Read(frames[i + 1].body))
                if (tag.type == 0x253f2fe)
                {
                    name = NameAt(tag.body, 0, tag.body.size());
                    for (char& c : name)
                        c = char(std::tolower(static_cast<unsigned char>(c)));
                    break;
                }
            m_Frames.push_back({Copy(records.subspan(4 + i * 56, 56)), Copy(frames[i + 1].raw), name});
        }
        const auto geometry = tRwSection::Read(top[2].body);
        for (size_t i = 1; i < geometry.size(); i++)
            m_Geometry.push_back(Copy(geometry[i].raw));
        for (size_t i = 3; i + 1 < top.size(); i++)
        {
            auto& p = top[i];
            Require(p.type == 20 && Word(p.body, 12) < count && Word(p.body, 16) < m_Geometry.size(),
                    "Invalid vehicle atomic");
            m_Parts.push_back({Word(p.body, 12), Word(p.body, 16), Copy(p.raw)});
        }
        m_Extension = Copy(top.back().raw);
    }

    Bytes CVehicleRig::Serialize() const
    {
        Bytes header, records, geometry;
        Number(header, m_Parts.size());
        header.resize(12);
        auto out = Chunk(1, header);
        Number(records, m_Frames.size());
        for (auto& f : m_Frames)
            Append(records, f.record);
        auto list = Chunk(1, records);
        for (auto& f : m_Frames)
            Append(list, f.extension);
        Append(out, Chunk(14, list));
        Number(geometry, m_Geometry.size());
        geometry = Chunk(1, geometry);
        for (auto& mesh : m_Geometry)
            Append(geometry, mesh);
        Append(out, Chunk(26, geometry));
        for (auto& part : m_Parts)
        {
            auto atom = part.atomic;
            Set(atom, 24, part.frame);
            Set(atom, 28, part.geometry);
            Append(out, atom);
        }
        Append(out, m_Extension);
        return Chunk(16, out);
    }

    bool CVehicleRig::Has(const std::string& name) const
    {
        return std::ranges::find(m_Frames, name, &tFrame::name) != m_Frames.end();
    }
    u32 CVehicleRig::Frame(const std::string& name) const
    {
        auto it = std::ranges::find(m_Frames, name, &tFrame::name);
        Require(it != m_Frames.end(), "Missing vehicle frame " + name);
        return it - m_Frames.begin();
    }
    void CVehicleRig::Rename(u32 id, const std::string& name)
    {
        auto& f = m_Frames.at(id);
        f.name = name;
        f.extension = Chunk(3, Chunk(0x253f2fe, AsBytes(name)));
    }
    u32 CVehicleRig::Add(const std::string& name, const Point& position, u32 parent)
    {
        const u32 index = m_Frames.size();
        m_Frames.push_back({Matrix(position, parent), {}, {}});
        Rename(index, name);
        return index;
    }
    std::pair<u32, u32> CVehicleRig::Layout(View geo)
    {
        const auto flags = Word(geo, 24), triangles = Word(geo, 28), count = Word(geo, 32);
        const Size pos = 40 + Size(count) * ((flags & 8 ? 4 : 0) + 8 * ((flags >> 16) & 255)) + 8ull * triangles;
        Require(Word(geo, 12) == 1 && count && Word(geo, 36) == 1 && !(flags & 0x1000000) &&
                    pos + 24 + count * 12ull <= geo.size() && Word(geo, pos + 16),
                "Invalid wheel geometry");
        return {u32(pos), count};
    }
    std::vector<CVehicleRig::Point> CVehicleRig::Vertices(u32 frame, bool absolute) const
    {
        const auto it = std::ranges::find(m_Parts, frame, &tPart::frame);
        Require(it != m_Parts.end(), "Missing suspension mesh");
        auto& geo = m_Geometry.at(it->geometry);
        const auto [offset, count] = Layout(geo);
        std::vector<Point> points;
        for (u32 i = 0; i < count; i++)
            points.push_back(Vector(geo, offset + 24 + i * 12));
        while (absolute && frame)
        {
            auto& m = m_Frames.at(frame).record;
            for (auto& point : points)
            {
                auto v = point;
                for (u32 j = 0; j < 3; j++)
                    point[j] = v[0] * Real(m, 4 * j) + v[1] * Real(m, 12 + 4 * j) + v[2] * Real(m, 24 + 4 * j) +
                               Real(m, 36 + 4 * j);
            }
            const auto parent = Word(m, 48);
            Require(parent < frame, "Cyclic vehicle hierarchy");
            frame = parent;
        }
        return points;
    }
    Bytes CVehicleRig::Hovercraft(View data)
    {
        CVehicleRig rig(data);
        if (rig.Has("gear_l"))
            return Copy(data);
        for (auto name : {"chassis_dummy", "rudder", "moving_prop", "static_prop"})
            rig.Frame(name);
        rig.Add("gear_l");
        return rig.Serialize();
    }
    Bytes CVehicleRig::PlaneWheels(View data)
    {
        CVehicleRig rig(data);
        int n = 0;
        for (auto& name : wheels)
            n += rig.Has(name + "_dummy");
        if (n == 4)
            return Copy(data);
        Require(!n, "Incomplete plane suspension");
        for (bool front : {true, false})
        {
            const std::string axle = front ? "wheel_front" : "wheel_rear";
            const u32 id = rig.Frame(axle);
            Require(Word(rig.m_Frames[id].record, 48) == rig.Frame(axle + "_dummy"), "Missing axle");
            const auto points = rig.Vertices(id, true);
            for (bool left : {true, false})
            {
                Point lo{}, hi{};
                bool first = true;
                for (auto& point : points)
                {
                    if (left ? point[0] >= 0 : point[0] <= 0)
                        continue;
                    if (first)
                        lo = hi = point;
                    first = false;
                    for (int i = 0; i < 3; i++)
                    {
                        lo[i] = std::min(lo[i], point[i]);
                        hi[i] = std::max(hi[i], point[i]);
                    }
                }
                Require(!first, "Missing plane landing gear");
                for (int i = 0; i < 3; i++)
                    lo[i] = (lo[i] + hi[i]) * .5;
                rig.Add(std::string("wheel_") + (left ? "l" : "r") + (front ? "f" : "b") + "_dummy", lo);
            }
        }
        return rig.Serialize();
    }
    Bytes CVehicleRig::Quad(View data)
    {
        CVehicleRig rig(data);
        const auto chassis = rig.Frame("chassis_hi");
        rig.Frame("chassis_dummy");
        std::set<u32> anchors;
        for (auto& name : wheels)
        {
            auto id = rig.Frame(name);
            auto& frame = rig.m_Frames[id].record;
            auto parent = Word(frame, 48);
            Require(parent == chassis && std::ranges::count(rig.m_Parts, id, &tPart::frame) == 1,
                    "Bad quad chassis");
            auto pos = Vector(frame, 36);
            while (parent)
            {
                auto& prev = rig.m_Frames.at(parent).record;
                for (u32 i = 0; i < 9; i++)
                    Require(std::abs(Real(prev, i * 4) - (i % 4 == 0)) < .00001, "Rotated quad chassis");
                for (u32 i = 0; i < 3; i++)
                    pos[i] += Real(prev, 36 + i * 4);
                Require(Word(prev, 48) < parent, "Cyclic quad");
                parent = Word(prev, 48);
            }
            for (u32 i = 0; i < 3; i++)
                Set(frame, 36 + i * 4, std::bit_cast<u32>(float(pos[i])));
            Set(frame, 48, 0);
            rig.Rename(id, name + "_dummy");
            anchors.insert(id);
        }
        rig.Rename(chassis, "chassis");
        const auto rf = rig.Frame("wheel_rf_dummy");
        const auto child = rig.Add("wheel", {}, rf);
        std::erase_if(rig.m_Parts,
                      [&](tPart& part)
                      {
                          if (part.frame == rf)
                              part.frame = child;
                          return anchors.contains(part.frame);
                      });
        return rig.Serialize();
    }

    void CVehicleRig::Restore(View game, u32 model)
    {
        const auto ptr = Word(game, Word(game, 60) + model * 4);
        Require(ptr && (Word(game, ptr + 16) & 255) == 6, "Invalid LCS vehicle");
        unsigned index = 0;
        for (auto name : {"headlights", "taillights", "ped_frontseat", "ped_backseat", "exhaust"})
        {
            auto position = Vector(game, ptr + 0x50 + 16 * index++);
            if (Has(name) || position == Point{})
                continue;
            for (double v : position)
                Require(std::abs(v) < 100, "Bad vehicle attachment");
            Add(name, position);
        }
    }
    void CVehicleRig::AddWheel(const CVehicleRig& donor, Bytes wheel, double scale)
    {
        Require(scale > 0 && scale < 10 && !Has("wheel"), "Invalid vehicle wheel");
        auto [pos, count] = Layout(wheel);
        auto resize = [&](u32 at) { Set(wheel, at, std::bit_cast<u32>(float(Real(wheel, at) * scale))); };
        for (u32 i = 0; i < 4; i++)
            resize(pos + i * 4);
        for (u32 i = 0; i < 3 * count; i++)
            resize(pos + 24 + 4 * i);
        const auto chassis = Frame("chassis_dummy");
        for (u32 i = 0; i < 12; i++)
            Require(std::abs(Real(m_Frames[chassis].record, i * 4) - (i < 9 && i % 4 == 0)) <= .002,
                    "Incompatible car chassis");
        for (auto& key : wheels)
        {
            Frame(key + "_dummy");
            donor.Frame(key + "_dummy");
        }
        for (u32 i = 0; i < m_Frames.size(); i++)
        {
            auto& f = m_Frames[i];
            const auto parent = Word(f.record, 48);
            if (f.name.starts_with("wheel_") && f.name.ends_with("_dummy") && parent == chassis)
                Set(f.record, 48, 0);
            if (f.name.starts_with("extra") && !parent && chassis < i)
                Set(f.record, 48, chassis);
        }
        const auto anchor = donor.Frame("wheel_rf_dummy");
        for (auto& part : donor.m_Parts)
        {
            auto frame = donor.m_Frames.at(part.frame);
            if (Word(frame.record, 48) != anchor)
                continue;
            auto transform = Matrix({}, Frame("wheel_rf_dummy"));
            std::copy_n(transform.begin(), 52, frame.record.begin());
            m_Parts.push_back({u32(m_Frames.size()), u32(m_Geometry.size()), part.atomic});
            m_Geometry.push_back(std::move(wheel));
            m_Frames.push_back(std::move(frame));
            return;
        }
        throw std::runtime_error("No SA wheel donor");
    }
    void CVehicleRig::Special(const std::string& type, u32 model)
    {
        if (type == "plane")
        {
            *this = CVehicleRig(PlaneWheels(Serialize()));
            return;
        }
        if (type == "boat")
        {
            Rename(Frame("chassis_hi"), "boat");
            Rename(Frame("chassis_vlo"), "boat_vlo");
            if (model == 192)
                Ferry();
            return;
        }
        if (type == "train")
        {
            Rename(Frame("door_lhs_dummy"), "door_lf_dummy");
            Rename(Frame("door_rhs_dummy"), "door_rf_dummy");
            return;
        }
        if (type != "heli")
            return;
        const std::map<std::string, std::string> rotors{{"bonnet_dummy", "static_rotor"},
                                                        {"windscreen_dummy", "moving_rotor"},
                                                        {"boot_dummy", "static_rotor2"},
                                                        {"bump_rear_dummy", "moving_rotor2"}};
        const auto count = m_Parts.size();
        for (u32 i = 0; i < count; ++i)
        {
            const auto parent = m_Parts[i].frame;
            const auto name = m_Frames[parent].name;
            auto child = [&](const std::string& key, bool duplicate = false)
            {
                auto part = m_Parts[i];
                part.frame = Add(key, {}, parent);
                if (duplicate)
                    m_Parts.push_back(part);
                else
                    m_Parts[i] = part;
            };
            if (auto it = rotors.find(name); it != rotors.end())
                Rename(parent, it->second);
            else if (name.starts_with("door_") && name.ends_with("_dummy"))
                child(name.substr(0, name.size() - 6) + "_ok");
            else if (name == "toprotor" || name == "backrotor")
            {
                const std::string suffix = name == "backrotor" ? "2" : "";
                Rename(parent, "rotor_pivot" + suffix);
                child("moving_rotor" + suffix, true);
                child("static_rotor" + suffix);
            }
            else if (name == "chassis_dummy")
                child("chassis_hi");
        }
        if (!Has("wheel_rf_dummy"))
            for (bool left : {true, false})
            {
                const auto id = Frame(left ? "skid_left" : "skid_right");
                auto point = Vector(m_Frames[id].record, 36);
                auto points = Vertices(id, false);
                auto ends = std::minmax_element(points.begin(), points.end(),
                                                [](auto& a, auto& b) { return a[1] < b[1]; });
                for (bool front : {true, false})
                {
                    auto v = point;
                    v[1] += (front ? *ends.second : *ends.first)[1];
                    Add(std::string("wheel_") + (left ? "l" : "r") + (front ? "f" : "b") + "_dummy", v);
                }
            }
        Require(Has("static_rotor") && Has("moving_rotor") && Has("wheel_rf_dummy"), "Incomplete helicopter");
    }

    // Partition the two threshold panels of the PS2 ferry into SA's separately
    // hinged doors. The two new deck triangles join the original threshold strips.
    void CVehicleRig::Ferry()
    {
        const auto hull = Frame("boat");
        auto it = std::ranges::find(m_Parts, hull, &tPart::frame);
        Require(it != m_Parts.end(), "Missing ferry hull");
        const auto part = *it;
        const auto data = m_Geometry[part.geometry];
        auto [sphere, count] = Layout(data);
        const auto flags = Word(data, 24), triangles = Word(data, 28);
        Require(flags == 0x10037 && count < 65531 && sphere + 24 + 24ull * count <= data.size(),
                "Unexpected ferry geometry");
        using Face = std::array<uint16_t, 4>;
        std::vector<Face> faces(triangles);
        memcpy(faces.data(), data.data() + sphere - 8 * triangles, triangles * 8);
        Bytes materials;
        for (auto& section : tRwSection::Read(View(data).subspan(12)))
            if (section.type == 8)
                materials = Copy(section.raw);
        const auto offset = Vector(m_Frames[hull].record, 36);
        auto points = Vertices(hull, false);
        for (auto& v : points)
            for (int j = 0; j < 3; j++)
                v[j] += offset[j];
        for (double y : {-17.27, 17.27})
            for (double x : {-5.32, 5.32})
                points.push_back({x, y, 2.8});
        auto geometry = [&](const std::vector<Face>& parts, Point origin)
        {
            std::map<u32, u32> ids;
            for (auto& f : parts)
                for (int i : {0, 1, 3})
                    ids[f[i]] = 0;
            Bytes raw;
            for (u32 field : {flags & ~1u, u32(parts.size()), u32(ids.size()), 1u})
                Number(raw, field);
            u32 index = 0;
            std::vector<Point> local;
            double radius2 = 0;
            for (auto& [id, mapped] : ids)
            {
                mapped = index++;
                auto p = points.at(id);
                if (id < count)
                    Append(raw, View(data).subspan(40 + 8 * id, 8));
                else
                {
                    Float(raw, 1.51 - p[0] * .282);
                    Float(raw, .15 + p[1] * .234);
                }
                for (int i = 0; i < 3; i++)
                    p[i] -= origin[i];
                radius2 = std::max(radius2, p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
                local.push_back(p);
            }
            std::map<u32, std::vector<u32>> batches;
            for (auto& f : parts)
            {
                for (int i = 0; i < 4; i++)
                    Number(raw, i == 2 ? f[i] : ids.at(f[i]), 2);
                for (int i : {1, 0, 3})
                    batches[f[2]].push_back(ids.at(f[i]));
            }
            PutPoint(raw, {});
            Float(raw, std::sqrt(radius2));
            Number(raw, 1);
            Number(raw, 1);
            for (auto& v : local)
                PutPoint(raw, v);
            for (auto& [id, mapped] : ids)
                if (id < count)
                    Append(raw, View(data).subspan(sphere + 24 + 12 * (count + id), 12));
                else
                    PutPoint(raw, {0, 0, 1});
            Bytes mesh;
            Number(mesh, 0);
            Number(mesh, batches.size());
            Number(mesh, parts.size() * 3);
            for (auto& [key, batch] : batches)
            {
                Number(mesh, batch.size());
                Number(mesh, key);
                for (auto v : batch)
                    Number(mesh, v);
            }
            Bytes body = Chunk(1, raw);
            Append(body, materials);
            Append(body, Chunk(3, Chunk(1294, mesh)));
            return Chunk(15, body);
        };
        for (int sign : {1, -1})
        {
            const auto frame = Frame(sign > 0 ? "door_front_dummy" : "door_back_dummy");
            Point origin{0, sign * 17.27, 6.6};
            std::vector<Face> selected;
            std::erase_if(faces,
                          [&](const Face& f)
                          {
                              for (int i : {0, 1, 3})
                              {
                                  auto& v = points.at(f[i]);
                                  if (sign * v[1] <= 16.35 || sign * v[1] >= 17.6 || v[2] <= 2.6 || v[2] >= 6.8)
                                      return false;
                              }
                              selected.push_back(f);
                              return true;
                          });
            Require(selected.size() >= 20 && selected.size() <= 64, "Invalid ferry doors");
            m_Frames[frame].record = Matrix(origin, 0);
            m_Parts.push_back({frame, u32(m_Geometry.size()), part.atomic});
            m_Geometry.push_back(geometry(selected, origin));
        }
        faces.push_back({uint16_t(count + 1), uint16_t(count), 2, uint16_t(count + 2)});
        faces.push_back({uint16_t(count + 3), uint16_t(count + 1), 2, uint16_t(count + 2)});
        m_Geometry[part.geometry] = geometry(faces, offset);
    }
} // namespace stories::install
