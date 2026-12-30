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
        const auto* bank = graph.HasTrafficData() ? &graph.Data() : nullptr;
        addresses.resize(graph.NodeCount(), {0xffff, 0xffff});
        for (unsigned i = 0; i < addresses.size(); ++i)
        {
            const auto p = graph.Position(i);
            const auto x = int16_t(p.x * 8), y = int16_t(p.y * 8);
            const auto source = graph.Flags(i);
            // GenerateCarCreationCoors2 takes a random index modulo the
            // link count. Never expose a zero-degree vehicle node to SA,
            // including searches that allow switched-off roads.
            if (i < graph.FirstPed() &&
                std::ranges::none_of(graph.Edges(i), [](const auto& edge) { return edge.lanes || edge.opposite; }))
            {
                addresses[i] = {0xffff, 0xffff};
                continue;
            }
            auto a = Area(x, y);
            auto& area = areas[a];
            addresses[i] = {uint16_t(a), uint16_t(area.nodes.size())};
            // CPathNode and Leeds disagree on the positions of water, roadblock,
            // highway and traffic frequency. Padding in the PS2 word is not a flag.
            const unsigned speed = (source >> (bank ? 10 : 11)) & 3;
            const unsigned chance = bank ? 15 - bank->thresholds[(source >> 12) & 3] : (source >> 16) & 15;
            u32 flags = (source & 0x10) | ((source & 0x180) >> 1) | (chance << 16);
            if (i < graph.FirstPed())
            {
                ++area.vehicles;
                flags |= speed == 2 ? 0x2000 : 0x1000;
            }
            if (source & 0x20)
                flags |= 0x100;
            if (graph.Closed(i))
                flags |= 0x20;
            area.nodes.push_back(
                {0, 0, x, y, int16_t(p.z * 8), 32766, 0, addresses[i], u8(graph.Width(i)), 0, flags});
        }

        // SA compares the pair (area, local ID) when it picks the lane sign.
        // The PS2 compares the global ID. Reorient both directions together.
        std::vector<uint16_t> navigation(graph.LaneCount(), 0xffff);
        for (unsigned i = 0; i < graph.FirstPed(); ++i)
            for (const auto& edge : graph.Edges(i))
            {
                const auto a = addresses[i], b = addresses[edge.to];
                if (a >= b || !(edge.lanes | edge.opposite))
                    continue;
                auto& list = areas[a.area].navigation;
                const auto id = graph.LaneIndex(edge.index);
                auto& dest = navigation.at(id);
                Require(list.size() < 1023 && dest == 0xffff, "invalid SA navigation link");
                dest = uint16_t((a.area << 10) | list.size());
                tNavigation link{};
                link.anchor = a;
                if (bank)
                {
                    const auto& p = bank->nodes[i];
                    const auto& q = bank->nodes[edge.to];
                    const int x = p.x - q.x, y = p.y - q.y;
                    const auto length = std::hypot(x, y);
                    Require(length > 0, "degenerate VCS navigation link");
                    link.x = int16_t((p.x + q.x) / 2);
                    link.y = int16_t((p.y + q.y) / 2);
                    link.dx = int8_t(std::lround(x * 100 / length));
                    link.dy = int8_t(std::lround(y * 100 / length));
                    link.width = std::max(p.width, q.width);
                    link.light = bank->lanes[id].anchorAndSignal >> 14;
                }
                else
                {
                    // LCS supplies the actual lane centre and quantized normal.
                    // Flip that normal when sector ordering reverses the anchor.
                    const auto& lane = graph.CarLink(id);
                    const int sign = lane.anchor == i ? 1 : -1;
                    link.x = lane.x;
                    link.y = lane.y;
                    link.dx = int8_t(sign * lane.dx);
                    link.dy = int8_t(sign * lane.dy);
                    link.width = lane.width;
                    link.light = lane.lights & 3;
                    if (lane.lights & 4)
                        bridgeLinks.push_back(dest);
                }
                // The SA light test compares the anchor to the destination.
                link.lanes = u8(edge.opposite | (edge.lanes << 3) | (link.light && !edge.signal ? 64 : 0));
                list.push_back(link);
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
                    link = navigation.at(graph.LaneIndex(edge.index));
                    Require(link != 0xffff, "missing SA navigation link");
                }
                area.indices.push_back(link);
                Require(addresses[edge.to].area < areas.size(), "link to isolated SA node");
                area.links.push_back(addresses[edge.to]);
                area.lengths.push_back(std::clamp<unsigned>(edge.cost, 1, 255));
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
