#include "World/TrafficData.h"

namespace stories
{
    tTrafficData::tRecord tTrafficData::PopulationAt(const tRecord& day, const tRecord& night, int hour)
    {
        // SLUS 368260 uses the night thresholds on both sides of the blend.
        // Only word 0 interpolates distinct values. The group switches at 5/19.
        if (hour >= 8 && hour < 19)
            return day;
        if (hour >= 22 || hour < 5)
            return night;
        const float k = (hour < 8 ? hour - 5 : hour - 19) * .33333334f;
        const float a = hour < 8 ? 1.f - k : k, b = hour < 8 ? k : 1.f - k;
        tRecord result{};
        for (unsigned i = 0; i < 35; ++i)
            result[i] = uint16_t((i ? night[i] : day[i]) * a + night[i] * b);
        result[35] = hour < 8 ? day[35] : night[35];
        return result;
    }

    void tTrafficData::Validate() const
    {
        Require(thresholds == std::array<u8, 4>{0, 4, 7, 15}, "unsupported SLUS-21590 traffic data");
        Require(pedLimit == 25 && interiorLimit == 30 && carLimit == 16 && carMultiplier == 0.7f &&
                    pedMultiplier == 0.4f,
                "unsupported population limits");
        unsigned cursor = 0, water = 0;
        std::array<unsigned, 3177> pairs{};
        for (unsigned id = 0; id < nodes.size(); ++id)
        {
            const auto& n = nodes[id];
            const unsigned count = n.flags & 15;
            Require(n.first == cursor && cursor + count <= (id < 3079 ? laneIndices.size() : connections.size()),
                    "invalid traffic adjacency range");
            if (id == 3079)
                Require(cursor == laneIndices.size(), "incomplete vehicle links");
            if (n.flags & 0x100)
            {
                Require(id < 3079, "pedestrian in water graph");
                ++water;
            }
            for (unsigned j = 0; j < count; ++j, ++cursor)
            {
                const unsigned target = connections[cursor] & 0x3fff;
                Require(target < nodes.size() && (id < 3079) == (target < 3079) &&
                            !((nodes[target].flags ^ n.flags) & 0x100),
                        "invalid traffic target");
                if (id >= 3079)
                    continue;
                unsigned index = laneIndices[cursor];
                Require(index < lanes.size(), "invalid lane record");
                unsigned anchor = lanes[index].anchorAndSignal & 0x3fff;
                Require(anchor == id || anchor == target, "invalid lane anchor");
                const unsigned other = anchor == id ? target : id;
                const unsigned dir = anchor == id ? 1 : 2;
                auto& pair = pairs[index];
                Require(!pair || ((pair >> 2) == other && !(pair & dir)), "invalid lane pair");
                pair |= (other << 2) | dir;
            }
        }
        Require(cursor == connections.size() && water == 378 &&
                    std::all_of(pairs.begin(), pairs.end(), [](auto p) { return (p & 3) == 3; }),
                "incomplete VCS path graph");
        for (auto z : zones)
            Require(z.type == 2 && z.day < records.size() && z.night < records.size(), "invalid population index");
        for (auto& r : records)
            Require(r[35] < pedestrians.size(), "invalid population group");
        for (unsigned id = 0; id < drivers.size(); ++id)
            Require(unsigned(types[id]) < relations.size() && unsigned(statIndex[id]) < stats.size(),
                    "invalid pedestrian profile");
        for (auto& row : pedestrians)
            for (int m : row)
                Require(m >= -1 && m < FirstVehicle, "invalid pedestrian model");
        for (unsigned i = 0; i < vehicles.size(); ++i)
        {
            Require(sizes[i] && sizes[i] <= vehicles[i].size(), "invalid traffic group size");
            for (unsigned j = 0; j < sizes[i]; ++j)
                Require(unsigned(vehicles[i][j] - FirstVehicle) < vehicleInfo.size(), "invalid traffic vehicle");
        }
    }

    namespace
    {
        // Version 1, US SLUS-21590. Use fixed-size tables with tagged lengths
        // so that additions and changes in packing cannot shift later fields silently.
        constexpr std::array<u8, 16> Header{'V', 'C', 'T', 'F', 1, 0, 0, 0, 'U', 'S', 0, '2', '1', '5', '9', '0'};
        template <class T, class F> void Tables(T& data, F visit)
        {
            visit("NODE", data.nodes);
            visit("LINK", data.connections);
            visit("COST", data.weights);
            visit("LANE", data.lanes);
            visit("LIDX", data.laneIndices);
            visit("ZONE", data.zones);
            visit("INFO", data.records);
            visit("CARS", data.vehicles);
            visit("SIZE", data.sizes);
            visit("RATE", data.vehicleInfo);
            visit("PEDS", data.pedestrians);
            visit("TYPE", data.types);
            visit("DRIV", data.drivers);
            visit("STAT", data.stats);
            visit("SIDX", data.statIndex);
            visit("RELS", data.relations);
            visit("GATE", data.thresholds);
            visit("PLIM", data.pedLimit);
            visit("ILIM", data.interiorLimit);
            visit("CLIM", data.carLimit);
            visit("CMUL", data.carMultiplier);
            visit("PMUL", data.pedMultiplier);
        }
    } // namespace

    Bytes tTrafficData::Encode() const
    {
        Validate();
        Bytes out(Header.begin(), Header.end());
        auto append = [&](const void* ptr, size_t size)
        {
            auto p = static_cast<const u8*>(ptr);
            out.insert(out.end(), p, p + size);
        };
        Tables(*this,
               [&](const char* name, const auto& value)
               {
                   const u32 size = sizeof(value);
                   append(name, 4);
                   append(&size, 4);
                   append(&value, size);
               });
        const auto digest = Hash256(out);
        append(digest.data(), digest.size());
        return out;
    }

    std::unique_ptr<tTrafficData> tTrafficData::Read(const fs::path& path)
    {
        auto data = std::make_unique<tTrafficData>();
        size_t size = Header.size();
        Tables(*data, [&](const char*, const auto& v) { size += 8 + sizeof(v); });
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        Require(file && file.tellg() == std::streamoff(size + 64), "missing or truncated traffic.dat");
        Bytes bytes(size);
        std::string digest(64, '\0');
        file.seekg(0);
        file.read(reinterpret_cast<char*>(bytes.data()), size);
        file.read(digest.data(), 64);
        Require(file && std::equal(Header.begin(), Header.end(), bytes.begin()) && Hash256(bytes) == digest,
                "invalid traffic.dat header or checksum");
        size_t cursor = Header.size();
        Tables(*data,
               [&](const char* name, auto& value)
               {
                   u32 length;
                   std::memcpy(&length, bytes.data() + cursor + 4, 4);
                   Require(!std::memcmp(bytes.data() + cursor, name, 4) && length == sizeof(value),
                           "invalid traffic.dat table");
                   std::memcpy(&value, bytes.data() + cursor + 8, length);
                   cursor += 8 + length;
               });
        data->Validate();
        return data;
    }
} // namespace stories
