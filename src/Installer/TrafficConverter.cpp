#include "Installer/TrafficConverter.h"
#include "World/TrafficData.h"
#include "Installer/ResourceImage.h"

namespace stories::install
{
    Bytes ConvertLibertyDrivers(CISOReader& disc)
    {
        const auto game = disc.GameData();
        const CResourceImage image(game);
        const auto models = image.Root(7, LibertyPedSlots * 4);
        // SLUS-21423 CPedModelInfo::m_carsCanDrive precedes the hit collision pointer.
        // Retain source slot numbers, including the holes before the first object.
        Bytes masks(LibertyPedSlots * 2);
        for (unsigned id = 0; id < LibertyPedSlots; ++id)
        {
            const auto field = models + id * 4;
            if (!Word(game, field))
                continue;
            const auto model = image.Resolve(field, 68);
            const auto mask = Word(game, model + 0x38);
            Require(game[model + 16] == 7 && mask <= UINT16_MAX, "Invalid LCS driver profile");
            masks[2 * id] = u8(mask);
            masks[2 * id + 1] = u8(mask >> 8);
        }
        return masks;
    }

    tRoadGraph ConvertTraffic(CISOReader& disc)
    {
        const auto game = disc.GameData();
        const CResourceImage image(game);
        const auto elf = disc.Read(disc.Find("SLUS_215.90"));
        auto data = std::make_unique<tTrafficData>();
        auto copy = [&](auto& table, size_t field)
        { image.Copy(image.Resolve(field, sizeof(table)), &table, sizeof(table)); };
        // g3DTZ sResourceImage: pThePaths, modelInfoPtrs, m_pCarArrays,
        // m_pTotalNumOfCarsOfRating, theZones, pedType, pedStats, pedGroups.
        const size_t graph = image.Root(0, 0x7ba8), zones = image.Root(10, 0x20);
        Require(Word(game, graph + 12) == 8387 && Word(game, graph + 16) == 3079 &&
                    Word(game, graph + 20) == 5308 && Word(game, graph + 26) == (6354u << 16 | 17652u) &&
                    Word(game, graph + 32) == 3177 && Word(game, zones + 24) >> 16 == 168 &&
                    (Word(game, zones + 28) & 0xffff) == 335,
                "unsupported VCS graph or population zones");
        copy(data->nodes, graph);
        copy(data->lanes, graph + 4);
        copy(data->laneIndices, graph + 8);
        copy(data->connections, graph + 0x7ba0);
        copy(data->weights, graph + 0x7ba4);
        const size_t info = image.Resolve(zones + 16, data->zones.size() * 56);
        for (size_t i = 0; i < data->zones.size(); ++i)
            image.Copy(info + i * 56, &data->zones[i], sizeof(tTrafficData::tZoneInfo));
        copy(data->records, zones + 20);
        copy(data->vehicles, 0x20 + 8 * 4);
        copy(data->sizes, 0x20 + 9 * 4);
        copy(data->pedestrians, 0x20 + 38 * 4);
        const auto types = image.Root(26, data->relations.size() * 4),
                   stats = image.Root(27, data->stats.size() * 4);
        for (unsigned i = 0; i < data->stats.size(); ++i)
            copy(data->stats[i], stats + i * 4);
        for (unsigned i = 0; i < data->relations.size(); ++i)
            copy(data->relations[i], types + i * 4);
        const size_t models = image.Root(7, (tTrafficData::FirstVehicle + data->vehicleInfo.size()) * 4);
        for (unsigned i = 0; i < data->vehicleInfo.size(); ++i)
        {
            const auto model = image.Resolve(models + 4 * (tTrafficData::FirstVehicle + i), 0x276);
            Require(game[model + 16] == 6, "invalid traffic vehicle model");
            data->vehicleInfo[i] = {game[model + 0x272], int8_t(game[model + 0x275])};
        }
        for (unsigned id = 0; id < data->drivers.size(); ++id)
        {
            const auto field = models + id * 4;
            if (!Word(game, field))
                continue;
            const auto model = image.Resolve(field, 17);
            if (game[model + 16] != 7)
                continue;
            image.Resolve(field, 64);
            data->types[id] = Word(game, model + 0x34);
            data->statIndex[id] = Word(game, model + 0x38);
            data->drivers[id] = Word(game, model + 0x3c);
            Require(unsigned(data->statIndex[id]) < data->stats.size() &&
                        unsigned(data->types[id]) < data->relations.size(),
                    "invalid VCS pedestrian profile");
        }
        // The verified SLUS executable maps file offset 0x1000 to VA 0x100000.
        const auto mask = Word(elf, 0x487498 - 0xff000);
        std::memcpy(data->thresholds.data(), &mask, 4);
        data->pedLimit = Word(elf, 0x488004 - 0xff000);
        data->interiorLimit = Word(elf, 0x488008 - 0xff000);
        data->carLimit = Word(elf, 0x48a9a8 - 0xff000);
        data->carMultiplier = std::bit_cast<float>(Word(elf, 0x48a680 - 0xff000));
        data->pedMultiplier = std::bit_cast<float>(Word(elf, 0x48a67c - 0xff000));
        data->Validate();

        // Keep both legacy text exports intact for existing tools and overrides.
        std::ostringstream roads, peds;
        for (unsigned id = 0; id < data->nodes.size(); ++id)
        {
            const auto& n = data->nodes[id];
            auto& out = id < 3079 ? roads : peds;
            out << id << ' ' << n.x << ' ' << n.y << ' ' << (n.z < 0 ? n.z - 100 : n.z) << ' ' << n.flags;
            if (id < 3079)
                for (unsigned j = n.first; j < n.first + (n.flags & 15); ++j)
                {
                    const auto& road = data->lanes[data->laneIndices[j]];
                    const auto shift = (road.anchorAndSignal & 0x3fff) == id ? 3 : 0;
                    out << ' ' << (data->connections[j] & 0x3fff) << ' ' << unsigned(data->weights[j]) << ' '
                        << ((road.flags >> shift) & 7);
                }
            out << '\n';
        }
        return {AsBytes(roads.str()), AsBytes(peds.str()), data->Encode()};
    }
} // namespace stories::install
