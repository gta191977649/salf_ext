#pragma once
#include "Core/General.h"

namespace stories
{
    // Little-endian SLUS records. Only named tables go on disk, never class state or pointers.
    struct tTrafficData
    {
        static constexpr char FileName[] = "data/paths/traffic.dat";
        struct tNode
        {
            int16_t x, y;
            int8_t z;
            u8 width;
            uint16_t first, flags;
        };
        struct tLane
        {
            uint16_t anchorAndSignal, flags;
        };
        struct tZoneInfo
        {
            char name[8];
            float min[3], max[3];
            i32 type, level;
            uint16_t day, night;
        };
        using tRecord = std::array<uint16_t, 36>;

        std::array<u8, 4> thresholds;
        std::array<tNode, 8387> nodes;
        std::array<uint16_t, 17652> connections;
        std::array<u8, 17652> weights;
        std::array<tLane, 3177> lanes;
        std::array<uint16_t, 6354> laneIndices;
        std::array<tZoneInfo, 168> zones;
        struct tVehicleInfo
        {
            u8 frequency;
            int8_t rating;
        };
        static constexpr int FirstVehicle = 170;
        std::array<tVehicleInfo, 111> vehicleInfo;
        std::array<tRecord, 335> records;
        struct tPedStats
        {
            i32 index;
            float fleeDistance, heading, attack, weakness;
            uint16_t flags;
            int8_t fear, temper, law, social;
            char name[24];
        };
        struct tPedType
        {
            u32 id, threats, avoid;
        };
        std::array<tPedStats, 42> stats;
        std::array<tPedType, 23> relations;
        std::array<i32, FirstVehicle> statIndex;
        std::array<std::array<i32, 16>, 71> pedestrians;
        std::array<std::array<i32, 25>, 13> vehicles;
        std::array<u32, 13> sizes;
        std::array<u32, FirstVehicle> drivers;
        std::array<i32, FirstVehicle> types;
        u32 pedLimit, interiorLimit, carLimit;
        float carMultiplier, pedMultiplier;

        static tRecord PopulationAt(const tRecord& day, const tRecord& night, int hour);
        void Validate() const;
        Bytes Encode() const;
        static std::unique_ptr<tTrafficData> Read(const fs::path& path);
    };
    static_assert(sizeof(tTrafficData::tPedStats) == 52 && sizeof(tTrafficData::tPedType) == 12);
    static_assert(sizeof(tTrafficData::tZoneInfo) == 44 && sizeof(tTrafficData::tVehicleInfo) == 2);
    static_assert(sizeof(tTrafficData::tNode) == 10 && sizeof(tTrafficData::tLane) == 4);
    static_assert(std::endian::native == std::endian::little && std::is_trivially_copyable_v<tTrafficData>);
} // namespace stories
