#include "Platform/SA/PathNetwork.h"

namespace stories::sa
{
    unsigned CPathNetwork::Area(int16_t x, int16_t y)
    {
        // SA grid coordinates are in 750 m sectors. Work in eighths to
        // preserve the negative side of a sector boundary exactly.
        auto tile = [](int q) { return std::clamp((q + 24000) / 6000, 0, 7); };
        return 8 * tile(y) + tile(x);
    }

    CPathNetwork::CPathNetwork(const CPathFind& graph)
    {
        const auto& data = graph.Data();
        for (unsigned i = 0; i < addresses.size(); ++i)
        {
            const auto& n = data.nodes[i];
            // GenerateCarCreationCoors2 takes a random index modulo the
            // link count. Never expose a zero-degree vehicle node to SA,
            // including searches that allow switched-off roads.
            if (i < graph.FirstPed() &&
                std::ranges::none_of(graph.Edges(i), [](const auto& edge) { return edge.lanes || edge.opposite; }))
            {
                addresses[i] = {0xffff, 0xffff};
                continue;
            }
            auto a = Area(n.x, n.y);
            auto& area = areas[a];
            addresses[i] = {uint16_t(a), uint16_t(area.nodes.size())};
            // CPathNode and Leeds disagree on the positions of water, roadblock,
            // highway and traffic frequency. Padding in the PS2 word is not a flag.
            const unsigned speed = (n.flags >> 10) & 3;
            const unsigned chance = 15 - data.thresholds[(n.flags >> 12) & 3];
            u32 flags = (n.flags & 0x10) | ((n.flags & 0x180) >> 1) | (chance << 16);
            if (i < graph.FirstPed())
            {
                ++area.vehicles;
                flags |= speed == 2 ? 0x2000 : 0x1000;
            }
            if (n.flags & 0x20)
                flags |= 0x100;
            if (graph.Closed(i))
                flags |= 0x20;
            area.nodes.push_back(
                {0, 0, n.x, n.y, int16_t(graph.Position(i).z * 8), 32766, 0, addresses[i], n.width, 0, flags});
        }

        // SA compares the pair (area, local ID) when it picks the lane sign.
        // The PS2 compares the global ID. Reorient both directions together.
        std::array<uint16_t, 3177> navigation;
        navigation.fill(0xffff);
        for (unsigned i = 0; i < graph.FirstPed(); ++i)
            for (const auto& edge : graph.Edges(i))
            {
                const auto a = addresses[i], b = addresses[edge.to];
                if (a >= b || !(edge.lanes | edge.opposite))
                    continue;
                const auto& p = data.nodes[i];
                const auto& q = data.nodes[edge.to];
                const int x = p.x - q.x, y = p.y - q.y;
                const auto length = std::hypot(x, y);
                auto& list = areas[a.area].navigation;
                Require(length > 0 && list.size() < 1023, "invalid SA navigation link");
                const auto id = data.laneIndices[edge.index];
                auto& dest = navigation[id];
                Require(dest == 0xffff, "duplicate SA navigation link");
                dest = uint16_t((a.area << 10) | list.size());
                // The SA light test compares the anchor to the destination.
                const auto light = data.lanes[id].anchorAndSignal >> 14;
                const auto lanes = edge.opposite | (edge.lanes << 3) | (light && !edge.signal ? 64 : 0);
                list.push_back({int16_t((p.x + q.x) / 2), int16_t((p.y + q.y) / 2), a,
                                int8_t(std::lround(x * 100 / length)), int8_t(std::lround(y * 100 / length)),
                                std::max(p.width, q.width), u8(lanes), uint16_t(light)});
            }

        for (unsigned i = 0; i < addresses.size(); ++i)
        {
            const auto here = addresses[i];
            if (here.area == 0xffff)
                continue;
            auto& area = areas[here.area];
            auto& node = area.nodes[here.id];
            Require(area.links.size() <= INT16_MAX, "SA link base overflow");
            node.first = int16_t(area.links.size());
            for (const auto& edge : graph.Edges(i))
            {
                uint16_t link = 0xffff;
                if (i < graph.FirstPed())
                {
                    // A zero/zero connection cannot be selected even as a last
                    // resort by SA's fallback at a junction.
                    if (!(edge.lanes | edge.opposite))
                        continue;
                    link = navigation[data.laneIndices[edge.index]];
                    Require(link != 0xffff, "missing SA navigation link");
                }
                area.indices.push_back(link);
                Require(addresses[edge.to].area < areas.size(), "link to isolated SA node");
                area.links.push_back(addresses[edge.to]);
                area.lengths.push_back(std::clamp<unsigned>(data.weights[edge.index], 1, 255));
                area.crossings.push_back(edge.crossing | (edge.pedestrianSignal << 1));
                ++node.flags;
            }
            Require(node.flags & 15, "empty SA adjacency");
        }

        // DoPathSearch rejects different flood IDs before searching. Derive
        // the components after dropping unusable links, including tile seams.
        unsigned flood = 0;
        std::vector<tAddress> stack;
        for (auto start : addresses)
        {
            if (start.area == 0xffff || areas[start.area].nodes[start.id].flood)
                continue;
            Require(++flood <= 255, "SA path component overflow");
            stack.push_back(start);
            while (!stack.empty())
            {
                auto current = stack.back();
                stack.pop_back();
                auto& area = areas[current.area];
                auto& node = area.nodes[current.id];
                if (node.flood)
                    continue;
                node.flood = u8(flood);
                for (unsigned j = 0; j < (node.flags & 15); ++j)
                    stack.push_back(area.links[node.first + j]);
            }
        }
    }

    Bytes CPathNetwork::tArea::Encode() const
    {
        Bytes blob;
        auto append = [&](const auto& values, unsigned extra = 0)
        {
            const auto bytes = values.size() * sizeof(values[0]);
            const auto pos = blob.size();
            blob.resize(pos + bytes + extra * sizeof(values[0]));
            if (bytes)
                std::memcpy(blob.data() + pos, values.data(), bytes);
        };
        append(
            std::array<u32, 5>{nodes.size(), vehicles, nodes.size() - vehicles, navigation.size(), links.size()});
        append(nodes);
        append(navigation);
        if (!links.empty())
        {
            constexpr unsigned reserve = 16 * 12;
            append(links, reserve);
            append(indices);
            append(lengths, reserve);
            append(crossings, reserve);
        }
        return blob;
    }
} // namespace stories::sa
