#pragma once
#include "World/PathFind.h"

namespace stories::sa
{
    // SA 1.0 US path sector stream, including the reserved interior link slots.
    class CPathNetwork
    {
    public:
        struct tAddress
        {
            uint16_t area, id;
            auto operator<=>(const tAddress&) const = default;
        };
        struct tNode
        {
            u32 next, prev;
            int16_t x, y, z, distance, first;
            tAddress address;
            u8 width, flood;
            u32 flags;
        };
        struct tNavigation
        {
            int16_t x, y;
            tAddress anchor;
            int8_t dx, dy;
            u8 width, lanes;
            uint16_t light;
        };
        static_assert(sizeof(tNode) == 28 && offsetof(tNode, flags) == 24);
        static_assert(sizeof(tNavigation) == 14 && offsetof(tNavigation, lanes) == 11);

        struct tArea
        {
            u32 vehicles = 0;
            std::vector<tNode> nodes;
            std::vector<tNavigation> navigation;
            std::vector<tAddress> links;
            std::vector<uint16_t> indices;
            Bytes lengths, crossings;
            Bytes Encode() const;
        };
        std::array<tArea, 64> areas;
        std::vector<tAddress> addresses;
        std::vector<uint16_t> bridgeLinks;
        explicit CPathNetwork(const CPathFind& graph);
        static unsigned Area(int16_t x, int16_t y);
    };
}
