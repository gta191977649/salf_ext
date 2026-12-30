// Unit-test two real VCS call sites, without an SA process or any gameplay claims.
#include "Scripts/Script.h"
#include "Game/VCS/ScriptCommands.h"
#include "Entities/Object.h"
#include "Debug/DebugFeed.h"
#include "Debug/DebugLog.h"
#include <sstream>
#include <thread>
#include "Audio/Adpcm.h"
#include "Renderer/TimeCycle.h"
#include "Renderer/EntityLights.h"
#include "Renderer/UserDisplay.h"
#include "Renderer/Credits.h"
#include "Cutscenes/CutsceneData.h"
#include "Cutscenes/CutsceneClock.h"
#include "Audio/Audio.h"
#include "World/PathFind.h"
#include "Platform/SA/PathNetwork.h"
#include "Entities/TransitRoute.h"
#include <iostream>
#include "Scripts/ScriptResources.h"
#include "Scripts/ScriptMarkers.h"
#include "Animation/AnimBlendAssociation.h"
#include "Animation/AnimMgr.h"
#include "Platform/SA/AnimInterpolator.h"
using namespace stories;
using enum stories::vcs::eScriptCommands;

// Decode the entry of every original segment. Exercise only the outer GOSUB,
// interrupt return, compare and branch in an isolated VM. No host calls or
// simulated mission objectives contribute to this test.
static void TestMissionInterrupts(const scm::CScriptImage& image)
{
    unsigned checked = 0, distinct = 0;
    for (size_t segment = 0; segment + 1 < image.m_Offsets.size(); ++segment)
    {
        auto vm = std::make_unique<scm::CScriptVM>(image);
        auto& scan = vm->StartNewScript(image.m_Offsets[segment], int(segment));
        while (scan.m_nCurrentIP < image.m_Offsets[segment + 1])
        {
            const auto command = vm->ReadCommand(scan);
            scan.m_nCurrentIP = command.next;
            if (command.op == COMMAND_TERMINATE_THIS_SCRIPT)
                break;
            if (command.op != COMMAND_GOSUB)
                continue;
            const auto check = vm->ReadCommand(scan);
            if (check.op != COMMAND_HAS_DEATHARREST_BEEN_EXECUTED)
                break;
            auto& normal = vm->StartNewScript(check.pc, int(segment));
            vm->ProcessNextCommand(normal);
            Require(!normal.m_bCondition, "unexpected death before interruption");
            const auto branch = vm->ReadCommand(normal);
            Require(branch.op == COMMAND_GOTO_IF_FALSE, "expected interrupt branch");
            vm->ProcessNextCommand(normal);
            Require(normal.m_nCurrentIP == vm->GetBranchTarget(normal, branch.args[0].AsInt()),
                    "normal return selected the interrupt path");

            auto& task = vm->StartNewScript(command.pc, int(segment));
            vm->ProcessNextCommand(task);
            const auto body = task.m_nCurrentIP;
            scm::SCRIPT_VAR flag(1);
            task.m_bDeathArrestEnabled = false;
            Require(!vm->InterruptForDeathArrest(task, flag), "disabled interrupts");
            task.m_bDeathArrestEnabled = true;
            for (int state : {0, 2, -1})
            {
                scm::SCRIPT_VAR inactive(state);
                Require(!vm->InterruptForDeathArrest(task, inactive) && inactive.AsInt() == state,
                        "interrupt without an active mission");
            }
            Require(task.m_nCurrentIP == body && task.m_Stack.size() == 1, "rejected interrupt modified task");
            task.m_nWake = 5000;
            task.m_bSkipWakeTime = true;
            task.m_nLogic = 22;
            scm::SCRIPT_VAR untouched(19);
            task.m_Stack.push_back({body, 0, {&untouched}, 1, true, true});
            task.m_nBase = 7;
            Require(vm->InterruptForDeathArrest(task, flag) && !flag.AsInt() && task.m_bDeathArrestExecuted &&
                        task.m_nCurrentIP == check.pc && task.m_Stack.empty() && !task.m_nBase &&
                        !task.m_nWake && !task.m_bSkipWakeTime && !task.m_nLogic && untouched.AsInt() == 19,
                    "interrupt did not restore the original outer frame");
            vm->ProcessNextCommand(task);
            Require(task.m_bCondition, "009D did not observe interruption");
            vm->ProcessNextCommand(task);
            Require(task.m_nCurrentIP == branch.next, "interruption skipped the SCM fallthrough");
            distinct += task.m_nCurrentIP != normal.m_nCurrentIP;
            ++checked;
            break;
        }
    }
    std::cout << "PS2 009D entry tests=" << checked << " distinct branches=" << distinct << "\n";
    Require(checked == 91 && distinct == 90, "unexpected death/arrest entry coverage");
}

static void TestAnimBlendInitialisation()
{
    using Pose = std::array<float, 7>;
    struct tHierarchy
    {
        sa::tAnimInterpolator interpolator;
        Pose poses[65];
    };
    static_assert(offsetof(tHierarchy, poses) == 0x4C);
    struct tSample
    {
        uintptr_t keys;
        int nodes, calls;
    };
    const Pose identity{0, 0, 0, 1, 0, 0, 0};
    const auto sample = +[](void* out, void* first, void* second, float time, void* custom)
    {
        auto& s = *static_cast<tSample*>(custom);
        const auto address = s.keys + 36 * s.calls++;
        Require(time == 0 && uintptr_t(first) == address && uintptr_t(second) == address + 36 * s.nodes,
                "wrong initial animation key pair");
        *static_cast<Pose*>(out) = {0, 0, 0, 1, 0, 0, 0};
    };
    sa::tAnimScheme scheme{sa::AnimBlendPlugin, 28, 36, {1, 2, sample, 3}};
    for (int nodes : {1, 32, 64})
    {
        tHierarchy h{};
        auto& anim = h.interpolator;
        anim.nodes = nodes;
        anim.maxStride = 36;
        for (uintptr_t keys : {0x10000018u, 0x44000018u, 0x60000018u, 0xF0000018u})
        {
            tSample s{keys, nodes, 0};
            sa::tAnimClip clip{&scheme, 2 * nodes, 0, 0, reinterpret_cast<void*>(keys), &s};
            anim.time = 9.f;
            for (auto& pose : h.poses)
                pose.fill(99.f);
            Require(sa::InitialiseAnimBlend(anim, clip) && s.calls == nodes && anim.clip == &clip &&
                        anim.time == 0 && uintptr_t(anim.next) == keys + 72 * nodes && anim.poseStride == 28 &&
                        anim.keyStride == 36 && anim.callbacks.interpolate == sample && anim.callbacks.add == 3,
                    "anim blend initialisation");
            for (int i = 0; i < nodes; ++i)
                Require(h.poses[i] == identity, "key pointers overwrote initial bone rotation");
            Require(h.poses[nodes][0] == 99.f, "wrote past clump poses");
        }
    }
    tHierarchy h{};
    auto& anim = h.interpolator;
    anim.nodes = 32;
    anim.maxStride = 36;
    sa::tAnimClip clip{&scheme, 64, 0, 0, reinterpret_cast<void*>(0x60000018u), nullptr};
    scheme.type = 0;
    Require(!sa::InitialiseAnimBlend(anim, clip) && !anim.clip, "unrelated RW scheme accepted");
    scheme.type = sa::AnimBlendPlugin;
    anim.maxStride = 24;
    Require(!sa::InitialiseAnimBlend(anim, clip) && !anim.clip, "undersized pose storage");
    anim.maxStride = 36;
    clip.keys = reinterpret_cast<void*>(0xFFFFFFF0u);
    Require(!sa::InitialiseAnimBlend(anim, clip) && !anim.clip, "animation address overflow");
    std::cout << "PASS RpAnimBlend initial poses, 1/32/64 nodes, high addresses and layout guards\n";
}

int main()
try
{
    TestAnimBlendInitialisation();
    {
        CCredits roll;
        std::array<unsigned, 256> widths{};
        widths.fill(8);
        const std::map<std::string, std::string> titles{{"CR01_01", "  ~n~  First  ~n~Second "},
                                                        {"CR02_01", "Next"}};
        Require(roll.Start(titles, 1, widths, 14) && roll.Lines().size() == 3 && roll.Lines()[0].top == 14 &&
                    roll.Lines()[2].top == 42 && roll.Scroll() == 48,
                "credits GXT section or blank line");
        Require(roll.Lines()[0].text == "First" && roll.Lines()[1].text == "Second",
                "credits padding changes the visible centre");
        auto fast = roll;
        for (unsigned i = 0; i < 120; ++i)
            roll.Process(i % 3 == 0 ? 9 : 8, false);
        fast.Process(50, true);
        Require(roll.Scroll() == 78 && fast.Scroll() == roll.Scroll(), "credits clock");
        roll.Process(22000, false);
        Require(roll.IsActive(), "credits finished early");
        roll.Process(1000, false);
        Require(!roll.IsActive(), "credits did not finish");
        fast.Stop();
        Require(!fast.IsActive() && !roll.Start(titles, 3, widths, 14), "credits cancellation or missing table");
    }
    const fs::path libertyPaths = "build/sandbox/update/gtalcs/data/paths";
    if (std::ifstream transit{libertyPaths / "transit.dat"})
    {
        auto verify = [](std::istream& input, unsigned nodes, unsigned stops, unsigned period)
        {
            CTransitRoute route;
            route.Load(input, stops);
            Require(route.m_Nodes.size() == nodes && route.m_Intervals.size() == 4 * stops + 1,
                    "LCS transport topology");
            for (unsigned i = 0; i < stops; ++i)
            {
                auto clock = route.StopTime(i, period);
                auto state = route.Sample(clock, period);
                Require(state.stopped && state.speed == 0 && !route.Sample(clock - 1, period).stopped &&
                            route.Sample(clock + period, period).distance == state.distance, "LCS station clock");
            }
            Require((route.Point(-5) - route.Point(route.m_fLength - 5)).GetLength() < .01f, "Track wrap");
        };
        verify(transit, 168, 3, 131072);
        verify(transit, 555, 4, 262144);
        for (int i = 0; i < 5; ++i)
        {
            CVector marker;
            Require(transit >> marker.x >> marker.y >> marker.z && std::abs(marker.x) < 6 &&
                        std::abs(marker.y) < 23 && marker.z >= 0, "LCS ferry marker");
        }
        std::ifstream ferry(libertyPaths.parent_path() / "maps/ferry.dat");
        verify(ferry, 50, 2, 262144);
    }
    if (fs::is_regular_file(libertyPaths / "pedgrp.dat"))
    {
        CPathFind paths;
        paths.Initialise(libertyPaths, std::cout);
        sa::CPathNetwork network(paths);
        unsigned cars = 0, pedestrians = 0, links = 0, roads = 0, signals = 0, seams = 0;
        std::map<unsigned, uint16_t> navigation;
        std::map<unsigned, unsigned> carComponents;
        unsigned pedestrianSeams = 0;
        for (unsigned i = 0; i < paths.NodeCount(); ++i)
        {
            const auto addr = network.addresses.at(i);
            const bool car = i < paths.FirstPed();
            if (addr.area == 0xffff)
            {
                Require(car && std::ranges::none_of(paths.Edges(i), [](const auto& e)
                        { return e.lanes || e.opposite; }), "missing LCS road");
                continue;
            }
            const auto& area = network.areas.at(addr.area);
            const auto& node = area.nodes.at(addr.id);
            const auto position = paths.Position(i);
            if (car)
                ++carComponents[node.flood];
            Require((addr.id < area.vehicles) == car && node.x == position.x * 8 && node.y == position.y * 8 &&
                        node.z == position.z * 8 && node.flood, "LCS node mismatch");
            unsigned j = node.first;
            for (const auto& edge : paths.Edges(i))
            {
                if (car && !(edge.lanes | edge.opposite))
                    continue;
                const auto other = network.addresses.at(edge.to);
                Require(area.links.at(j) == other && area.lengths.at(j) == std::max(1u, unsigned(edge.cost)) &&
                            network.areas.at(other.area).nodes.at(other.id).flood == node.flood,
                        "LCS path connection mismatch");
                const auto nav = area.indices.at(j++);
                if (!car)
                {
                    Require(nav == 0xffff, "pedestrian with car link");
                    pedestrianSeams += addr.area != other.area;
                    ++links;
                    continue;
                }
                const auto id = paths.LaneIndex(edge.index);
                const auto& source = paths.CarLink(id);
                const auto& lane = network.areas.at(nav >> 10).navigation.at(nav & 1023);
                const int sign = (addr < other) == (source.anchor == i) ? 1 : -1;
                Require(navigation.emplace(id, nav).first->second == nav &&
                            lane.anchor == std::min(addr, other) && lane.x == source.x && lane.y == source.y &&
                            lane.dx == sign * source.dx && lane.dy == sign * source.dy &&
                            ((lane.lanes >> (addr < other ? 3 : 0)) & 7) == edge.lanes &&
                            (lane.light && bool(lane.lanes & 64) == (addr > other)) == bool(edge.signal),
                        "LCS lane direction or signal mismatch");
                ++roads;
                seams += addr.area != other.area;
                signals += bool(edge.signal);
            }
            Require(j > unsigned(node.first) && j == node.first + (node.flags & 15), "LCS adjacency mismatch");
            ++(car ? cars : pedestrians);
        }
        Require(pedestrians == 3323 && links == 6906 && pedestrianSeams == 244 && paths.m_PedGroups.size() == 37,
                "LCS pedestrian graph");
        std::vector<unsigned> sizes;
        for (const auto& [component, size] : carComponents)
            sizes.push_back(size);
        std::ranges::sort(sizes);
        Require(sizes == std::vector<unsigned>{4, 8, 9, 2131}, "LCS road components");
        Require(cars == 2152 && roads == 4526 && navigation.size() == 2263 && signals == 346 && seams == 154,
                "LCS navigation graph");
        Require(network.bridgeLinks.size() == 3, "LCS bridge links");
        for (const auto& [id, nav] : navigation)
            Require(bool(paths.CarLink(id).lights & 4) ==
                        (std::ranges::find(network.bridgeLinks, nav) != network.bridgeLinks.end()),
                    "LCS bridge signal address");
        paths.SetBridgeState(0);
        Require(paths.BridgeLights(), "LCS bridge closed");
        paths.SetBridgeState(1);
        Require(!paths.BridgeLights(), "LCS bridge open");
        paths.SetBridgeState(2);
        paths.UpdateBridge(52000);
        Require(paths.BridgeLights(), "LCS timed bridge closure");
        paths.UpdateBridge(20000);
        Require(!paths.BridgeLights(), "LCS timed bridge reopening");
        std::cout << "PASS LCS native graph cars=" << cars << " pedestrians=" << pedestrians
                  << " navigation=" << navigation.size() << " signals=" << signals << " seams=" << seams << "\n";
    }
    {
        CPathFind roads;
        roads.Initialise("build/sandbox/update/gtavcs/data/paths", std::cout);
        const auto& traffic = roads.Data();
        unsigned water = 0, vehicleLinks = 0, pedestrianLinks = 0, lights = 0, crossings = 0;
        for (unsigned i = 0; i < traffic.nodes.size(); ++i)
        {
            water += roads.Water(i);
            for (auto& e : roads.Edges(i))
            {
                Require(e.from == i && roads.Edge(e.index).to == (traffic.connections[e.index] & 0x3fff),
                        "bad road link");
                if (i < roads.FirstPed())
                {
                    ++vehicleLinks;
                    lights += e.signal != 0;
                }
                else
                {
                    ++pedestrianLinks;
                    crossings += e.crossing;
                }
            }
        }
        Require(water == 378 && vehicleLinks == 6354 && pedestrianLinks == 11298 && lights && crossings,
                "traffic counts");
        auto network = std::make_unique<sa::CPathNetwork>(roads);
        unsigned reversed = 0, dropped = 0, isolated = 0, nativeLights = 0, nativeLinks = 0;
        for (unsigned i = 0; i < traffic.nodes.size(); ++i)
        {
            const auto address = network->addresses[i];
            if (address.area == 0xffff)
            {
                Require(i < roads.FirstPed() && address.id == 0xffff, "invalid omitted SA node");
                ++isolated;
                for (const auto& e : roads.Edges(i))
                {
                    Require(!e.lanes && !e.opposite, "omitted usable vehicle node");
                    ++dropped;
                }
                continue;
            }
            const auto& area = network->areas[address.area];
            const auto& node = area.nodes[address.id];
            const auto p = roads.Position(i);
            Require(node.address == address && node.x == p.x * 8 && node.y == p.y * 8 && node.z == p.z * 8 &&
                        node.width == traffic.nodes[i].width &&
                        (address.id < area.vehicles) == (i < roads.FirstPed()) && node.flood &&
                        bool(node.flags & 128) == roads.Water(i),
                    "SA path location or type");
            unsigned j = node.first;
            for (auto& e : roads.Edges(i))
            {
                if (i < roads.FirstPed() && !(e.lanes | e.opposite))
                {
                    ++dropped;
                    continue;
                }
                auto to = network->addresses[e.to];
                Require(area.links[j] == to && area.lengths[j] == traffic.weights[e.index] &&
                            area.crossings[j] == (e.crossing | (e.pedestrianSignal << 1)) &&
                            node.flood == network->areas[to.area].nodes[to.id].flood,
                        "SA link reference");
                const auto index = area.indices[j++];
                if (i >= roads.FirstPed())
                    continue;
                ++nativeLinks;
                const auto& nav = network->areas[index >> 10].navigation.at(index & 1023);
                const auto other = roads.Position(e.to);
                const bool anchor = address < to;
                const auto signal = (bool(nav.lanes & 64) == !anchor) ? nav.light : 0;
                nativeLights += signal != 0;
                reversed += anchor && i > e.to;
                Require(nav.anchor == std::min(address, to) && ((nav.lanes >> (anchor ? 3 : 0)) & 7u) == e.lanes &&
                            signal == e.signal && nav.width == std::max(node.width, traffic.nodes[e.to].width) &&
                            std::abs(nav.x / 8.f - (p.x + other.x) * .5f) <= .0625f &&
                            std::abs(nav.y / 8.f - (p.y + other.y) * .5f) <= .0625f &&
                            ((p.x - other.x) * nav.dx + (p.y - other.y) * nav.dy) * (anchor ? 1 : -1) > 0,
                        "SA lane, sign, median or signal reversed");
            }
            Require(j > unsigned(node.first) && j - node.first == (node.flags & 15), "SA link count");
        }
        Require(nativeLinks == 6286 && dropped == 68 && isolated == 35 && reversed == 58 && nativeLights == lights,
                "missing native lane coverage");
        std::cout << "PASS SA sectors=64 nodes=" << traffic.nodes.size() - isolated << " isolated=" << isolated
                  << " vehicleLinks=" << nativeLinks << " zeroLanePairs=" << dropped / 2
                  << " reoriented=" << reversed << " lights=" << nativeLights << "\n";
        const auto channel = roads.FindWaterNode({-256.875f, 1016.f, 6.f});
        const auto bank = channel - roads.Position(1163);
        Require(std::abs(bank.GetLength() - 10.f) < .001f && bank.y >= 0.f && bank.z == 0.f,
                "water node lateral offset");
        Require((roads.FindWaterNode(roads.Position(1164)) - roads.Position(1164)).GetLength() == 0.f,
                "water node with no width");
        Require(roads.FindWaterNode({9000.f, 9000.f, 0.f}).GetLength() == 0.f, "missing water node");
        for (bool ped : {false, true})
        {
            unsigned node = ped ? roads.FirstPed() : 0;
            while (roads.Closed(node) || roads.Edges(node).size() < 3)
                ++node;
            const auto p = roads.Position(node);
            const auto g = roads.Generation();
            roads.SwitchRoads(p, p, ped, true);
            Require(roads.Closed(node) && roads.Generation() == g + 1, "close junction");
            roads.SwitchRoads(p, p, ped, true);
            Require(roads.Generation() == g + 1, "idempotent closure");
            roads.SwitchRoads(p, p, ped, false);
            Require(!roads.Closed(node) && roads.Generation() == g + 2, "reopen junction");
        }
        auto day = traffic.records[0], night = day;
        day[0] = 18;
        day[35] = 5;
        night[0] = 6;
        night[24] = 20;
        Require(tTrafficData::PopulationAt(day, night, 7)[24] == 20 &&
                    tTrafficData::PopulationAt(day, night, 5)[35] == 5 &&
                    tTrafficData::PopulationAt(day, night, 8) == day &&
                    tTrafficData::PopulationAt(day, night, 19) == night &&
                    tTrafficData::PopulationAt(day, night, 22) == night,
                "PS2 zone time changes");
        // The native groups accept 23 car and 21 ped slots. Boat ratings
        // share one SA group, while each land rating has a separate group.
        unsigned boats = 0;
        for (unsigned i = 0; i < traffic.sizes.size(); ++i)
        {
            Require(traffic.sizes[i] <= 23, "SA car group overflow");
            if (i >= 9)
                boats += traffic.sizes[i];
            for (unsigned j = 0; j < traffic.sizes[i]; ++j)
            {
                auto model = traffic.vehicles[i][j];
                Require(model >= 170 && model <= 280 && (traffic.vehicleInfo[model - 170].rating >= 9) == (i >= 9),
                        "invalid land or water group");
            }
        }
        Require(boats > 0 && boats <= 23, "SA boat group overflow");
        std::cout << "PASS traffic water=" << water << " lights=" << lights << " crossings=" << crossings
                  << " closures, model groups and clock boundaries\n";
        // The opening truck starts between two nodes. Check the same road
        // in reverse to exercise clipping at the destination as well.
        CVector from{-1435.41f, -314.63f, 14.8f}, to{-1607.32f, -314.54f, 15.22f};
        for (int direction = 0; direction < 2; ++direction)
        {
            const auto path = roads.FindRoute(from, to);
            Require(path.size() == 6 && roads.IsStraightRoute(from, to, path), "road endpoint backtracking");
            std::swap(from, to);
        }
        // Sample the actual SA navigation entries, including both directions
        // of a divided road and a single-lane boulevard with a median.
        for (auto [a, b] : {std::pair{CVector{-823.125f, -646.875f, 10.f}, CVector{-812.25f, -771.25f, 9.f}},
                            std::pair{CVector{-99.375f, -914.75f, 9.f}, CVector{-74.875f, -1033.25f, 9.f}}})
            for (int direction = 0; direction < 2; ++direction)
            {
                const auto nodes = roads.FindRoute(a, b, true);
                Require(nodes.size() == 3, "script road nodes changed");
                const auto from = network->addresses[roads.Nearest(nodes[0], false, false, true)];
                const auto to = network->addresses[roads.Nearest(nodes[1], false, false, true)];
                const auto& area = network->areas[from.area];
                const auto& node = area.nodes[from.id];
                bool checked = false;
                for (unsigned j = node.first; j < node.first + (node.flags & 15); ++j)
                    if (area.links[j] == to)
                    {
                        const auto link = area.indices[j];
                        const auto& nav = network->areas[link >> 10].navigation.at(link & 1023);
                        const auto dx = (nav.anchor == from ? -1 : 1) * nav.dy * .01f;
                        const auto centre = dx * (2.5f + nav.width / 16.f);
                        Require((direction ? centre : -centre) > 2.f && (nav.lanes & 7) && (nav.lanes & 56),
                                "SA divided road lane orientation");
                        checked = true;
                    }
                Require(checked, "missing SA boulevard link");
                std::swap(a, b);
            }
        // Off-road start with a 55.5 m gap to the first legal lane.
        // A direct line would cross the water south of the lot.
        const CVector lot{-1091.05f, 1225.17f, 8.4f}, street{-907.98f, -1076.06f, 13.69f};
        const auto detour = roads.FindRoute(lot, street);
        Require(detour.size() > 2 && detour.front().y > lot.y && !roads.IsStraightRoute(lot, street, detour),
                "off-road start lost the road graph");
        Require(roads.FindRoute({9000, 9000, 0}, street).empty(), "route outside graph");
        const CVector start{}, end{100.f, 0.f, 0.f};
        Require(!roads.IsStraightRoute(start, end, {{20.f, 10.f, 0.f}}), "route cut a corner");
        Require(!roads.IsStraightRoute(start, end, {{20.f, 0.f, 8.f}}), "route crossed levels");
        Require(!roads.IsStraightRoute(start, end, {{30.f, 0.f, 0.f}, {20.f, 0.f, 0.f}}), "route skipped U-turn");
        std::cout << "PASS road endpoint projection, lane alignment, detours and levels\n";
    }
    {
        debug::CDebugFeed feed;
        feed.Add("missing\r\n", debug::eFeedTone::Warning, 100);
        feed.Add("other", debug::eFeedTone::Text, 200);
        feed.Add("missing", debug::eFeedTone::Warning, 500, 22);
        Require(feed.Lines().size() == 2 && feed.Lines()[0].count == 23, "interleaved repeat");
        Require(debug::CDebugFeed::Alpha(8000) == 1.f && debug::CDebugFeed::Alpha(9000) == .5f &&
                    debug::CDebugFeed::Alpha(10000) == 0.f,
                "feed opacity");
        feed.Expire(10200);
        Require(feed.Lines().size() == 1 && feed.Lines()[0].count == 23, "repeat refresh");
        feed.Add("missing", debug::eFeedTone::Warning, 10500);
        Require(feed.Lines()[0].count == 1, "expired repeat");
        for (unsigned i = 0; i < 30; ++i)
            feed.Add(std::to_string(i), debug::eFeedTone::Text, 11000);
        Require(feed.Lines().size() == 10 && feed.Lines().front().text == "20", "feed capacity");
        Require(feed.Page(true, 11100) && feed.Lines().back().text == "19", "previous page");
        const float start = feed.ScrollEnd(11100);
        Require(feed.ScrollEnd(11260) == start - 1.5625f && feed.ScrollEnd(11420) == start - 5.f &&
                    feed.ScrollEnd(11740) == start - 10.f,
                "slower Bezier easing");
        feed.Add("new", debug::eFeedTone::Text, 11200);
        Require(feed.Lines().back().text == "19", "incoming messages moved scrollback");
        const float reverse = feed.ScrollEnd(11300);
        feed.Page(false, 11300);
        Require(feed.ScrollEnd(11300) == reverse && feed.ScrollEnd(11350) > reverse, "smooth reverse");
        Require(feed.Lines().back().text == "29", "next page");
        feed.Page(false, 11400);
        Require(feed.Browsing() && feed.ScrollEnd(11400) < start, "Page Down skipped the return animation");
        feed.Page(false, 12000);
        Require(!feed.Browsing() && feed.Lines().back().text == "new", "live tail");
        feed.Expire(22000);
        Require(feed.Lines().empty() && feed.Page(true, 22000) && feed.Lines().back().text == "new",
                "missing faded history");
        Require(feed.Opacity(feed.Lines().back(), 22090) == .5f, "history fade in");
        feed.Expire(32000);
        Require(!feed.Browsing() && feed.Lines().empty(), "history timeout");
        for (int i = 0; i < 200; ++i)
            feed.Add(std::to_string(i), debug::eFeedTone::Text, 33000);
        for (int i = 0; i < 40; ++i)
            feed.Page(true, 34000);
        Require(feed.Lines().front().text == "72", "history capacity or oldest page");
        Require(feed.ScrollEnd(34640) > 118.f && feed.ScrollEnd(42000) == 10.f, "stacked pages accelerated");
        std::cout << "Verified feed cap, interleaved repeats, scrollback, expiry and fade\n";
    }
    {
        debug::CDebugFeed feed;
        debug::CDebugLog::Enable(true);
        std::ostringstream file;
        debug::CDebugLog::CBuffer buffer(file.rdbuf());
        std::ostream log(&buffer);
        log << "RESOURCE " << "ERROR bad icon\nRADIO error bad sample\nCONSOLE ERROR query\n";
        debug::CDebugLog::Forward("WARNING SFX unavailable");
        debug::CDebugLog::Forward("WARNING MISSING handled by Record");
        std::thread worker(
            []()
            {
                for (int i = 0; i < 23; ++i)
                    debug::CDebugLog::Created("vehicle");
            });
        worker.join();
        debug::CDebugLog::Drain(feed, 100);
        Require(file.str() == "RESOURCE ERROR bad icon\nRADIO error bad sample\nCONSOLE ERROR query\n",
                "runtime log changed");
        Require(feed.Lines().size() == 4 && feed.Lines()[0].tone == debug::eFeedTone::Error &&
                    feed.Lines()[1].tone == debug::eFeedTone::Error &&
                    feed.Lines()[2].tone == debug::eFeedTone::Warning &&
                    feed.Lines().back().tone == debug::eFeedTone::Success && feed.Lines().back().count == 23,
                "global feed routing");
        debug::CDebugLog::Error("stale");
        debug::CDebugLog::Enable(false);
        debug::CDebugLog::Enable(true);
        debug::CDebugLog::Drain(feed, 200);
        Require(feed.Lines().size() == 4, "old session log");
        debug::CDebugFeed quiet;
        debug::CDebugLog::Created("0218 CREATE_PICKUP");
        log << "BLOCKED worker severity=FATAL bad output\n";
        debug::CDebugLog::Drain(quiet, 300, false);
        debug::CDebugLog::Created("0218 CREATE_PICKUP");
        debug::CDebugLog::Drain(quiet, 400, false);
        quiet.Expire(20000);
        const auto& quick = quiet.RenderLines(true);
        Require(quiet.RenderLines().empty() && quick.size() == 2 && quick[0].count == 2 &&
                    quick[0].tone == debug::eFeedTone::Success && quick[1].tone == debug::eFeedTone::Error,
                "T lost hidden creation or error history");
        quiet.Add("reply", debug::eFeedTone::Text, 21000);
        Require(quiet.Lines().size() == 1 && quiet.RenderLines(true).size() == 3, "quiet command response");
        debug::CDebugLog::Enable(false);
    }
    {
        using Blend = CAnimBlendAssociation;
        CAnimManager manager;
        std::ostringstream catalog;
        for (int n = 0; n < 10; ++n)
            catalog << (n < 5 ? "0 " : "30 ") << 2 + n % 5 << " 354 walk " << (n < 5 ? "man" : "player")
                    << " ped clip" << n << ' ' << n << '\n';
        for (int n = 0; n < 5; ++n)
            catalog << "83 " << 2 + n << " 354 walk scene scene alt" << n << ' ' << 10 + n << '\n';
        std::istringstream table(catalog.str());
        manager.Load(table);
        const CAnimationStyleDescriptor host[] = {{"rocket", "rocket", 7, 1, nullptr, nullptr},
                                                  {"PLAYER", "ped", 7, 6, nullptr, nullptr},
                                                  {"man", "ped", 7, 6, nullptr, nullptr}};
        manager.BindStyles(host);
        Require(manager.ToHostMoveGroup(30) == 1 && manager.ToScriptMoveGroup(1) == 30 &&
                    manager.ToHostMoveGroup(0) == 2 && manager.ToHostMoveGroup(83) < 0,
                "animation mapping depended on numeric host ordering");
        Require(manager.Find(30, 2)->clip == "clip5" && manager.Find(0, 2)->clip == "clip0" &&
                    !manager.Find(10, 2) && manager.Variants(2)->size() == 3,
                "action IDs collided across movement groups");
        Require(manager.MoveClip(83, 0)->clip == "alt0" && manager.MoveClip(83, 1)->clip == "alt2" &&
                    manager.MoveClip(83, 2)->clip == "alt3" && manager.MoveClip(83, 3)->clip == "alt4" &&
                    !manager.MoveClip(83, 4) && !manager.MoveClip(88, 0),
                "streamed movement slots must skip the backwards walk");
        static_assert(Blend::ToScriptFlags(6) == (Blend::LOOPED | Blend::REMOVE_ON_BLEND | Blend::PARTIAL));
        static_assert(Blend::ToScriptFlags(12) ==
                      (Blend::REMOVE_ON_BLEND | Blend::REMOVE_ON_FINISH | Blend::PARTIAL));
        static_assert(Blend::ToScriptFlags(0x100012) == (Blend::LOOPED | Blend::PARTIAL));
        static_assert(Blend::ToScriptFlags(Blend::LOOPED) == Blend::LOOPED);
        CScriptHandles handles;
        handles.Register(5, 7);
        handles.Register(12, 9);
        handles.Register(6, 7);
        handles.Register(6, 9);
        Require(handles.Release(7) == std::vector<int>{5}, "owner cleanup leaked across missions");
        Require(handles.Contains(6) && handles.Contains(12) && !handles.Contains(5), "handle reuse");
        Require(handles.Release(9).size() == 2 && handles.Entries().empty(), "release survivor");
    }
    {
        tOnscreenTimer clock;
        clock.Freeze(1, true);
        clock.Start(7, true, 2, "time", {});
        Require(clock.Process(123, 300) == 123 && clock.index == 7, "freeze before timer start");
        clock.Release(3);
        clock.Clear();
        clock.Start(8, false, 2, "time", {});
        Require(clock.Process(5, 100) == 5, "clock replacement reset the global pause");
        clock.Release(1);
        Require(clock.Process(5, 100) == 105 && clock.index == 8, "release freeze without clearing timer");
        clock.Freeze(2, true);
        clock.Freeze(2, false);
        Require(clock.Process(105, 100) == 205, "unfreeze");
        clock.Release(2);
        Require(clock.index == -1 && !clock.freezeOwner, "timer cleanup");

        CScriptMarkers markers;
        Require(!markers.DrawRing(1, 0, {}, {}, -1.f, {}) &&
                    markers.DrawRing(1, 0, {}, {0, 3, 4}, 6.f, {1, 2, 3}), "race hoop");
        const auto& rings = markers.Collect(0);
        Require(rings.size() == 1 && rings[0].ring && rings[0].radius == 6.f && rings[0].colour[2] == 3 &&
                    std::fabs(rings[0].direction.z - .8f) < .0001f, "race hoop direction");
        markers.BeginFrame();
        Require(markers.Collect(0).empty(), "stale race hoop");
    }
    for (int fps : {24, 30, 60, 120, 144})
    {
        tOnscreenTimer up{7, false, 1, "time"}, down{8, true, 1, "time"};
        int elapsed = 0, remaining = 60000;
        for (int frame = 1; frame <= fps * 60; ++frame)
        {
            const int dt = frame * 1000 / fps - (frame - 1) * 1000 / fps;
            elapsed = up.Process(elapsed, dt);
            remaining = down.Process(remaining, dt);
            Require(elapsed == frame * 1000 / fps && remaining == 60000 - elapsed, "timer direction or drift");
        }
        Require(down.Process(remaining, 1) == 0 && down.index == -1 && up.index == 7, "timer expiry");
        Require(up.Process(INT32_MAX - 2, 10) == INT32_MAX, "timer overflow");
    }
    {
        CCutsceneData::tTrack track;
        track.translated = true;
        track.keys = {{{0, 0, 0, 1}, {0, 0, 0}, 0}, {{0, 0, 0, 1}, {2, -4, 1}, 1}};
        const CVector reset{4, 5, 0.75f};
        const auto sample = track.Sample(.5f);
        Require((track.LocalPosition(sample, reset, false, false) - CVector{5, 3, 1.25f}).GetLength() == 0.f,
                "Rigid cutscene frame lost the DFF rest translation");
        Require((track.LocalPosition(sample, reset, true, false) - sample.position).GetLength() == 0.f,
                "Skin translation counted the rest pose twice");
        Require((track.LocalPosition(sample, reset, false, true) - reset).GetLength() == 0.f,
                "Extracted translation leaked into the local frame");
        track.translated = false;
        Require((track.LocalPosition(sample, reset, true, false) - reset).GetLength() == 0.f,
                "Rotation-only track moved the local frame");
    }
    {
        CCutsceneClock clock;
        for (int fps : {24, 30, 60, 90, 120, 144, 240})
        {
            clock.Reset(36000.);
            double previous = 2160.;
            for (int frame = 1; frame <= fps * 10; ++frame)
            {
                double ms = 36000. + frame * 1000. / fps;
                double sample = clock.Advance(1000. / fps, ms, false);
                Require(sample > previous && std::abs(sample - ms * .06) < 1e-6, "FPS-dependent pose");
                previous = sample;
            }
        }
        clock.Reset(0.);
        double time = 0., previous = 0.;
        for (int i = 0; i < 1200; ++i)
        {
            double elapsed = i % 2 ? 1. : 15.6666666667;
            time += elapsed;
            double sample = clock.Advance(elapsed, std::floor(time / 10.) * 10., false);
            Require(sample > previous && std::abs(sample - time * .06) < 1., "buffered audio drift");
            if (i)
                Require(std::abs(sample - previous - .5) < .08, "paired presentation jitter");
            previous = sample;
        }
        Require(clock.Advance(500., 10500., false) == 630., "long stall recovery");
        clock.Reset(10500.);
        Require(clock.Advance(0., 10500., false) == 630., "resume advanced a frozen pose");
        Require(clock.Advance(1., 10600., true) == 636., "last audio sample");
        Require(clock.Advance(250., 10600., true) == 651., "camera stopped before its silent tail");
        std::cout << "Verified 24-240 FPS, uneven pacing, gaps and cutscene clock resume\n";
    }
    {
        CCutsceneData movie("build/sandbox/update/gtavcs/anim", "JERA1");
        std::ifstream camera("build/cinematics/jera1/camera.bin", std::ios::binary);
        camera.seekg(16);
        Require(movie.m_Frames.size() == 8413 && movie.m_Clips.size() == 7 && movie.m_Captions.size() == 34,
                "JERA1 metadata");
        for (auto& frame : movie.m_Frames)
        {
            CCutsceneData::Frame reference;
            Require(camera.read((char*)reference.data(), sizeof reference) && frame == reference,
                    "JERA1 camera mismatch");
        }
        for (size_t i = 1; i < movie.m_Frames.size(); ++i)
        {
            auto& a = movie.m_Frames[i - 1];
            auto& b = movie.m_Frames[i];
            for (unsigned j = 0; j < 6; ++j)
                if (std::abs(a[j] - b[j]) > .1f)
                    Require(movie.m_ShotStarts[i], "unmarked DAT cut at " + std::to_string(i));
        }
        std::ifstream text("build/cinematics/jera1/cues.tsv");
        for (auto& cue : movie.m_Captions)
        {
            std::string key, line;
            unsigned start, end;
            Require(text >> start >> end >> key && start == cue.start && end == cue.stop && key == cue.key,
                    "JERA1 captions mismatch");
            std::getline(text, line);
        }
        std::cout << "Verified JERA1 camera frames, clips and caption timing from cuts.img\n";
    }
    {
        const fs::path dir = "build/sandbox/update/gtavcs/data";
        auto model = std::make_unique<CTimeCycle>();
        auto& c = *model;
        c.LoadTimeCycle(dir / "timecyc.dat");
        c.LoadWeather(dir / "weather.dat");
        c.Force(4, true);
        c.Process(6, 0);
        auto dawn = c.Sample(6, .5f);
        Require(dawn[15] == 114.5f && dawn[16] == 172.f && dawn[17] == 221.5f, "VCS dawn sky");
        // The PS2 point-light multiplier can exceed one. It never scales the corona RGB.
        Require(c.Sample(23, 0.f)[29] == 24.6f && c.Sample(0, 0.f)[29] == 1.f &&
                    std::abs(c.Sample(23, .25f)[29] - 18.7f) < .00001f,
                "VCS sprite brightness");
        for (const auto& row : c.m_aTable)
        {
            Require(CEntityLights::CoronaRadius(2.f, row[28]) == 2.f * row[28] &&
                        CEntityLights::CoronaRadius(-2.f, row[28]) == 2.f,
                    "2DFX radius");
            Require(CEntityLights::PointChannel(255.f / 256.f, row[29]) == 255.f * row[29] / 256.f,
                    "2DFX point brightness");
        }
        // vcw451 uses RGB 255/148/52 and shadow strength 40.
        Require(CEntityLights::ShadowChannel(255, 40) == 124 && CEntityLights::ShadowChannel(148, 40) == 72 &&
                    CEntityLights::ShadowChannel(52, 40) == 24,
                "2DFX streetlight shadow");
        Require(CEntityLights::ShadowChannel(255, 255) == 126 && CEntityLights::ShadowChannel(255, 0) == 0,
                "2DFX shadow saturation");
        auto midnight = c.Sample(23, .5f);
        for (int i = 0; i < 56; i++)
            Require(midnight[i] == std::lerp(c.m_aTable[119][i], c.m_aTable[96][i], .5f), "midnight rollover");
        c.Palette(4, false);
        Require(c.Sample(6, .5f)[0] == c.m_aTable[148][0], "interior extra colours");
        c.Palette(-1, false);
        Require(c.Sample(6, .5f) == dawn, "exterior colours");
        c.Force(5, false);
        c.Process(6, 1);
        Require(c.m_State.next == 4, "delayed weather change");
        c.Process(7, 1);
        Require(c.m_State.old == 4 && c.m_State.next == 5 && c.m_State.index == 0, "hurricane");
        c.Force(-1, false);
        for (int i = 1; i <= 256; i++)
        {
            c.Process((7 + i) % 24, 1);
            Require(c.m_State.next == c.m_aSequence[i % 256], "natural weather progression");
        }
        for (int i = 0; i < 8; i++)
        {
            c.Force(i, true);
            Require(c.Sample(12, 0) == c.m_aTable[i * 24 + 12], "weather ID");
        }
        c.Force(-1, true);
        Require(c.m_State.forced == -1 && c.m_State.next == 7, "release forced weather");
        std::cout << "Verified VCS sky, filters, eight IDs and 256 weather steps\n";
    }
    for (bool unknown : {false, true})
    {
        scm::CScriptImage demo;
        demo.m_Bytes = {0, 0, u8(unknown ? 0xff : 3), u8(unknown ? 0x87 : 0), 0, 0};
        demo.m_aArity[2047] = -2;
        std::ostringstream log;
        auto strict = std::make_unique<scm::CTheScripts>(demo, log, scm::eScriptMode::Strict);
        try
        {
            strict->Process(0);
        }
        catch (const std::runtime_error&)
        {
        }
        auto& last = strict->m_Recent[1];
        Require(strict->m_bEnded && !strict->m_Failure.empty() && strict->m_nTrace == 2 && last.pc == 2 &&
                    strict->m_VM.m_Active.front()->m_nCurrentIP == 2 && last.opcode == (unknown ? 0x87ff : 3) &&
                    last.status == (unknown ? scm::eOpcodeStatus::Unknown : scm::eOpcodeStatus::Missing),
                "strict failure lost the opcode or fault site");
    }
    // A resident process can stop at a missing predicate without guessing the
    // result, touching its stack, or blocking the parent at its next WAIT.
    for (bool unknown : {false, true})
    {
        scm::CScriptImage im;
        im.m_Bytes = {
            0x79, 0, 7, 13, 1, 0, 1, 1, 0, 1, 1, 0, 1, u8(unknown ? 0xff : 3), u8(unknown ? 0x87 : 0x80)};
        im.m_nMainSize = im.m_Bytes.size();
        im.m_aArity[0x79] = im.m_aArity[1] = 1;
        im.m_aArity[2047] = -2;
        std::ostringstream log;
        auto r = std::make_unique<scm::CTheScripts>(im, log, scm::eScriptMode::Gameplay);
        r->m_CanSuspendWorker = [] { return true; };
        r->Process(1);
        Require(r->m_VM.m_Active.size() == 2, "worker startup");
        auto& child = *r->m_VM.m_Active.back();
        child.m_nLogic = 2;
        child.m_aLocalVars[0] = 1026;
        child.m_Stack.emplace_back();
        r->Process(1);
        Require(child.m_bSuspended && child.m_nCurrentIP == 13 && child.m_nLogic == 2 && !child.m_bCondition &&
                    child.m_aLocalVars[0].AsInt() == 1026 && child.m_Stack.size() == 1 &&
                    r->m_VM.m_Active.front()->m_nCurrentIP == 10,
                "worker fault escaped or changed its state");
        Require(r->m_Recent[2].status == (unknown ? scm::eOpcodeStatus::Unknown : scm::eOpcodeStatus::Missing),
                "missing background diagnostic");
        r->Process(1);
        Require(!r->m_bEnded && r->m_Failure.empty() && r->m_VM.m_Active.front()->m_nCurrentIP == 13 &&
                    log.str().find("SUSPENDED ") == log.str().rfind("SUSPENDED ") &&
                    log.str().find("SUSPENDED ") != std::string::npos,
                "worker was retried or main script stopped");
    }
    for (int scenario = 0; scenario < 6; ++scenario)
    {
        scm::CScriptImage im;
        im.m_Bytes = {3, 0};
        std::ostringstream log;
        auto r = std::make_unique<scm::CTheScripts>(
            im, log, scenario == 5 ? scm::eScriptMode::Strict : scm::eScriptMode::Gameplay);
        auto& t = *r->m_VM.m_Active.front();
        t.m_bResidentWorker = scenario != 0;
        t.m_bMissionScoped = scenario == 1;
        r->m_CanSuspendWorker = [scenario] { return scenario != 2; };
        if (scenario == 3)
            im.m_aArity[3] = 1; // truncated operand
        if (scenario == 4)
            r->m_Dispatch = [](auto&, auto&) -> bool { throw std::runtime_error("engine fault"); };
        try
        {
            r->Process(0);
        }
        catch (const std::runtime_error&)
        {
        }
        Require(!t.m_bSuspended && r->m_bEnded && !r->m_Failure.empty() && t.m_nCurrentIP == 0,
                "fatal command escaped the assertion path");
    }
    {
        scm::CScriptImage im;
        im.m_Bytes = {0xd9, 0, 1, 1, 1, 1, 1, 0, 1};
        im.m_aArity[COMMAND_ADD_ONE_OFF_SOUND] = 4;
        im.m_aArity[COMMAND_WAIT] = 1;
        std::ostringstream log;
        auto r = std::make_unique<scm::CTheScripts>(im, log, scm::eScriptMode::Gameplay);
        auto& t = *r->m_VM.m_Active.front();
        t.m_bCondition = true;
        t.m_nLogic = 3;
        r->Process(0);
        Require(r->m_Recent[0].status == scm::eOpcodeStatus::Missing && t.m_bCondition && t.m_nLogic == 3 &&
                    t.m_nCurrentIP == 9 && !r->m_bEnded && r->m_Failure.empty(),
                "optional sound changed script state");
    }
    std::cout << "Verified gameplay isolation, optional notifications and fatal SCM guards\n";
    // The real scheduler must advance across a missing notification in a mission,
    // not alter the current logical expression or spam the same site each tick.
    {
        scm::CScriptImage demo;
        demo.m_Bytes = {0x9e, 3, 0x05, 2, 1, 1, 1, 1, 1, 0, 1};
        demo.m_aArity[0x205] = 4;
        demo.m_aArity[COMMAND_WAIT] = 1;
        std::ostringstream log;
        auto scripts = std::make_unique<scm::CTheScripts>(demo, log, scm::eScriptMode::Gameplay);
        auto& owner = *scripts->m_VM.m_Active.front();
        owner.m_bMissionScoped = true;
        owner.m_nMissionId = 44;
        owner.m_nLogic = 2;
        owner.m_bCondition = true;
        owner.m_aLocalVars[24] = 1030;
        for (int i = 0; i < 2; ++i)
        {
            owner.m_nCurrentIP = 0;
            scripts->Process(1);
            Require(owner.m_nCurrentIP == 11 && owner.m_nLogic == 2 && owner.m_bCondition &&
                        owner.m_aLocalVars[24].AsInt() == 1030 && !scripts->m_bEnded &&
                        scripts->m_Recent[i * 3].severity == scm::eScriptSeverity::Info &&
                        scripts->m_Recent[i * 3 + 1].severity == scm::eScriptSeverity::Warning &&
                        scripts->m_Recent[i * 3 + 1].status == scm::eOpcodeStatus::Missing &&
                        scripts->m_Recent[i * 3 + 2].severity == scm::eScriptSeverity::None,
                    "SCM severity leaked");
        }
        auto lines = log.str();
        Require(lines.find("WARNING MISSING ") != std::string::npos &&
                    lines.find("WARNING MISSING ") == lines.rfind("WARNING MISSING ") &&
                    scripts->m_Unsupported[0x205] == 2,
                "duplicate warning or lost hit");
        scripts->m_bStrictOverride = true;
        owner.m_nCurrentIP = 2;
        try
        {
            scripts->Process(1);
        }
        catch (const std::runtime_error&)
        {
        }
        Require(scripts->m_bEnded && scripts->m_Severity == scm::eScriptSeverity::Fatal && owner.m_nCurrentIP == 2,
                "strict override ignored");
    }
    for (int scenario = 0; scenario < 5; ++scenario)
    {
        scm::CScriptImage demo;
        demo.m_Bytes = {0x07, 1, 1, 1, 0x51, 0, 1, 1};
        demo.m_aArity[0x107] = demo.m_aArity[0x51] = 2;
        if (scenario == 2)
        {
            demo.m_Bytes[4] = 0x7f; // predicate
            demo.m_aArity[0x7f] = 2;
        }
        if (scenario == 3)
        {
            demo.m_Bytes[4] = 4; // NOT SET_TEXT_SCALE
            demo.m_Bytes[5] = 0x82;
            demo.m_aArity[0x204] = 2;
        }
        std::ostringstream log;
        auto scripts = std::make_unique<scm::CTheScripts>(
            demo, log, scenario == 4 ? scm::eScriptMode::Strict : scm::eScriptMode::Gameplay);
        scripts->m_Dispatch = [](auto&, const auto& cmd) { return cmd.op == COMMAND_SET_PLAYER_CONTROL; };
        scripts->m_CanSuspendWorker = [] { return true; };
        auto& thread = *scripts->m_VM.m_Active.front();
        thread.m_nCurrentIP = scenario == 1 ? 0 : 4;
        thread.m_bResidentWorker = true;
        try
        {
            scripts->Process(1);
        }
        catch (const std::runtime_error&)
        {
        }
        Require(thread.m_nCurrentIP == 4 && thread.m_bSuspended == (scenario == 0) &&
                    scripts->m_bEnded == (scenario != 0) &&
                    scripts->m_Severity ==
                        (scenario == 0 ? scm::eScriptSeverity::Error : scm::eScriptSeverity::Fatal),
                "unsafe worker isolation");
    }
    std::cout << "Verified INFO, WARNING, ERROR, FATAL, protected workers and strict override\n";
    // Exploration alone may supply a comparison result for a missing predicate.
    // An unknown signature must stop before consuming its arguments.
    for (bool handled : {false, true})
    {
        scm::CScriptImage demo;
        demo.m_Bytes = {0, 0, 3, 0, 0xff, 0x87};
        demo.m_aArity[2047] = -2;
        std::ostringstream log;
        auto r = std::make_unique<scm::CTheScripts>(demo, log, scm::eScriptMode::Exploration);
        std::vector<scm::eOpcodeStatus> seen;
        r->m_Dispatch = [&](scm::CRunningScript&, const scm::tScriptCommand&) { return handled; };
        r->m_Observe = [&](auto&, auto&, scm::eOpcodeStatus s) { seen.push_back(s); };
        try
        {
            r->Process(0);
        }
        catch (const std::runtime_error&)
        {
        }
        Require(r->m_bEnded && r->m_VM.m_Active[0]->m_nCurrentIP == 4 &&
                    seen == std::vector<scm::eOpcodeStatus>{scm::eOpcodeStatus::VM,
                                                            handled ? scm::eOpcodeStatus::Host
                                                                    : scm::eOpcodeStatus::Missing,
                                                            scm::eOpcodeStatus::Unknown},
                "bad diagnostic status");
    }
    {
        CADPCMDecoder codec;
        short pcm[56]{};
        u8 block[16] = {0, 0, 0x8f, 0x17};
        codec.Block(block, pcm, 1024);
        Require(pcm[0] == -4096 && pcm[1] == 0 && pcm[2] == -32768 && pcm[4] == 28672 && pcm[6] == 4096,
                "ADPCM order");
        Require(CAERadioTrackManager::ToDisc(68929323) == uint64_t(68929323) * 256 / 308,
                "radio position overflow");
        Require(CAERadioTrackManager::ToScript(CAERadioTrackManager::ToDisc(308 * 32768)) == 308 * 32768,
                "scripted stream position round trip");
    }
    {
        auto image = std::make_unique<scm::CScriptImage>();
        image->m_nMainSize = 32;
        auto engine = std::make_unique<scm::CScriptVM>(*image);
        Require(engine->GetScriptFrameStep() == 0.f, "zero time must not move an object");
        for (int fps : {24, 30, 60, 90, 120, 144, 240})
        {
            int elapsed = 0;
            float travel = 0.f;
            for (int frame = 1; travel < 9.46f && frame <= 2 * fps; ++frame)
            {
                const int now = frame * 1000 / fps;
                engine->m_fTimeStep = float(now - elapsed) / 20.f;
                travel += .2f * engine->GetScriptFrameStep();
                elapsed = now;
            }
            Require(elapsed >= 1576 && elapsed <= 1577 + 1000 / fps, "frame-dependent gate travel");
        }
        for (const unsigned fps : {30u, 60u, 120u, 144u, 240u})
        {
            engine->m_nClock = 0;
            unsigned previous = 0, frames = 0, timer = 0;
            for (unsigned frame = 1; frame <= 10 * fps; ++frame)
            {
                const auto now = frame * 1000 / fps;
                const auto tick = engine->AdvanceClock(now - previous);
                previous = now;
                timer += tick;
                frames += tick != 0;
                Require(engine->m_nClock == now, "camera clock quantized by script cadence");
            }
            Require(frames == 300 && timer == 10000, "frame-dependent script loop or timer drift");
            Require(!engine->AdvanceClock(0), "zero-time render frame resumed a script");
        }
        engine->m_nClock = 0;
        engine->m_fTimeStep = 0.f;
        auto& mission = engine->StartNewScript(0, 1);
        scm::tScriptCommand units{};
        units.op = COMMAND_ARE_MEASUREMENTS_IN_METRES;
        units.operation = engine->m_Image.Lookup(units.op).operation;
        engine->ProcessOneCommand(mission, units);
        Require(mission.m_bCondition, "US retail unit query mismatch");
        units.neg = true;
        engine->ProcessOneCommand(mission, units);
        Require(!mission.m_bCondition, "8291 double negation");
        scm::SCRIPT_VAR feet;
        scm::tScriptCommand convert{};
        convert.op = COMMAND_CONVERT_METRES_TO_FEET;
        convert.operation = engine->m_Image.Lookup(convert.op).operation;
        convert.args = {{scm::SCRIPT_VAR::FromFloat(1.5f)}, {feet, &feet}};
        engine->ProcessOneCommand(mission, convert);
        Require(feet.AsFloat() == 5.f, "0292 retail scale");
        convert.op = COMMAND_CONVERT_METRES_TO_FEET_INT;
        convert.operation = engine->m_Image.Lookup(convert.op).operation;
        convert.args = {{scm::SCRIPT_VAR(-2)}, {feet, &feet}};
        engine->ProcessOneCommand(mission, convert);
        Require(feet.AsInt() == -6, "0297 signed truncation");
        scm::SCRIPT_VAR flags(0x51);
        scm::tScriptCommand clear{};
        clear.op = COMMAND_BITWISE_AND;
        clear.operation = engine->m_Image.Lookup(clear.op).operation;
        clear.args = {{scm::SCRIPT_VAR(0x10)}, {flags, &flags}, {flags, &flags}};
        engine->ProcessOneCommand(mission, clear);
        Require(flags.AsInt() == 0x41, "048E failed to clear the mask or changed unrelated flags");
        scm::tScriptCommand start{};
        start.op = COMMAND_START_NEW_SCRIPT;
        start.operation = engine->m_Image.Lookup(start.op).operation;
        start.args.push_back({scm::SCRIPT_VAR(12)});
        engine->ProcessOneCommand(mission, start);
        auto& worker = *engine->m_Active.back();
        engine->ProcessOneCommand(worker, start);
        Require(worker.m_nMissionId == -1 && engine->m_Active.back()->m_nOwnerId == mission.m_nOwnerId,
                "nested worker lost its mission owner");
        Require(engine->StartNewScript(0, 1).m_nOwnerId != mission.m_nOwnerId,
                "replayed mission reused resources");
    }
    scm::CScriptImage im;
    im.Load("build/disc");
    TestMissionInterrupts(im);
    {
        auto vm = std::make_unique<scm::CScriptVM>(im);
        auto& t = vm->StartNewScript(0x54250, 13);
        const auto wait = vm->ReadCommand(t);
        vm->m_nClock = 1200;
        Require(wait.op == COMMAND_MESSAGE_WAIT && vm->ProcessNextCommand(t) == scm::CScriptVM::Yield &&
                    t.m_nCurrentIP == wait.next && t.m_nWake == 7200 && t.m_bSkipWakeTime,
                "VCS message wait duration and cancellation flag");
        for (u32 pc : {0x384F0, 0x3853F})
        {
            auto& debug = vm->StartNewScript(pc);
            const auto condition = vm->ReadCommand(debug);
            debug.m_nLogic = 22;
            Require(condition.op == COMMAND_UNKNOWN_TIMER_COMMAND_2151 &&
                        vm->ProcessNextCommand(debug) == scm::CScriptVM::Continue &&
                        debug.m_bCondition == condition.neg && debug.m_nLogic == 21,
                    "debug IF reads the instruction NOT bit exactly once");
        }
    }
    {
        // Execute the retail PHI_A02 temperature update in isolation. No
        // external heat input. Compare the accumulator and the SCM integer
        // read by the HUD, not just the number of calls to AdvanceClock.
        constexpr u32 begin = 0xCACCD, end = 0xCAD12;
        for (const unsigned fps : {30, 60, 90, 120, 144, 240})
        {
            auto vm = std::make_unique<scm::CScriptVM>(im);
            auto& task = vm->StartNewScript(begin, 47);
            unsigned previous = 0;
            for (unsigned frame = 1; frame <= 30 * fps; ++frame)
            {
                const unsigned now = frame * 1000 / fps;
                const unsigned delta = vm->AdvanceClock(now - previous);
                previous = now;
                if (!delta)
                    continue;
                task.m_nCurrentIP = begin;
                for (int budget = 12; task.m_nCurrentIP != end; --budget)
                    Require(budget > 0 && task.m_nCurrentIP >= begin && task.m_nCurrentIP < end &&
                                vm->ProcessNextCommand(task) == scm::CScriptVM::Continue,
                            "unexpected temperature update control flow");
                const float value = vm->m_aScriptSpace[5547].AsFloat();
                Require(std::abs(value - float(now) * 0.00045f) < 0.017f &&
                            vm->m_aScriptSpace[5538].AsInt() == int(value),
                        "temperature bar speed or display changed with render rate");
            }
            Require(vm->m_aScriptSpace[5538].AsInt() == 13, "unexpected temperature after 30 seconds");
        }
    }
    {
        // Cross-check compiled rules against the review ledger and decode every
        // actual low-severity call on disc without dispatching it to SA.
        std::ifstream file("src/Scripts/ScriptOpcodePolicy.csv");
        std::string line;
        Require(bool(std::getline(file, line)), "missing opcode review ledger");
        std::map<u32, std::string> expected;
        while (std::getline(file, line))
        {
            // The five identifier columns contain no quoted text.
            std::istringstream row(line);
            std::string id, name, arity, scope, level;
            std::getline(row, id, ',');
            std::getline(row, name, ',');
            std::getline(row, arity, ',');
            std::getline(row, scope, ',');
            std::getline(row, level, ',');
            scm::tScriptCommand command;
            command.op = std::stoul(id, nullptr, 16);
            command.args.resize(std::stoul(arity));
            Require(expected.emplace(command.op, level).second &&
                        level == scm::CScriptOpcodePolicy::Name(scm::CScriptOpcodePolicy::Classify(command)) &&
                        command.args.size() == size_t(im.m_aArity.at(command.op)),
                    "opcode rule mismatch " + id + " level=" + level +
                        " actual=" + scm::CScriptOpcodePolicy::Name(scm::CScriptOpcodePolicy::Classify(command)) +
                        " count=" + std::to_string(im.m_aArity.at(command.op)));
            if (level == "WARNING" || level == "INFO")
            {
                command.out = 1;
                Require(scm::CScriptOpcodePolicy::Classify(command) == scm::eScriptSeverity::Fatal,
                        "skipped output");
                command.out = 0;
                command.neg = true;
                Require(scm::CScriptOpcodePolicy::Classify(command) == scm::eScriptSeverity::Fatal,
                        "skipped predicate");
            }
        }
        std::ostringstream report;
        auto scripts = std::make_unique<scm::CTheScripts>(im, report, scm::eScriptMode::Gameplay);
        auto& vm = scripts->m_VM;
        scm::CRunningScript t;
        t.m_nCurrentIP = im.m_nEntry;
        size_t sites = 0;
        std::set<u32> seen;
        while (t.m_nCurrentIP < im.m_Offsets.back())
        {
            const auto cmd = vm.ReadCommand(t);
            auto rule = expected.find(cmd.op);
            if (rule != expected.end())
            {
                seen.insert(cmd.op);
                Require(scm::CScriptOpcodePolicy::Name(scm::CScriptOpcodePolicy::Classify(cmd)) == rule->second,
                        "unexpected operand form for " + rule->second);
                if (rule->second == "INFO" || rule->second == "WARNING")
                {
                    t.m_nLogic = 3;
                    t.m_bCondition = true;
                    Require(vm.ProcessOneCommand(t, cmd) == scm::CScriptVM::Continue &&
                                t.m_nCurrentIP == cmd.next && t.m_nLogic == 3 && t.m_bCondition &&
                                scripts->m_Status == scm::eOpcodeStatus::Missing &&
                                scm::CScriptOpcodePolicy::Name(scripts->m_Severity) == rule->second,
                            "fallback altered the original control flow");
                    ++sites;
                }
            }
            t.m_nCurrentIP = cmd.next;
        }
        Require(seen.size() == expected.size() && scripts->m_Reported.size() == sites, "unexercised policy row");
        std::cout << "Verified " << seen.size() << " compiled rules and " << sites << " optional sites\n";
    }
    {
        scm::CScriptVM vm(im);
        auto& root = vm.StartNewScript(0x79c0);
        Require(vm.ProcessNextCommand(root) == scm::CScriptVM::Continue && vm.m_Active.size() == 2,
                "resident worker launch");
        auto& worker = *vm.m_Active.back();
        Require(worker.m_bResidentWorker && !worker.m_bMissionScoped, "incorrect worker scope");
        worker.m_nCurrentIP = 0x32e94;
        worker.m_aLocalVars[0] = 1026;
        auto test = vm.ReadCommand(worker);
        Require(test.op == COMMAND_IS_CAR_UPRIGHT && test.neg && test.next == 0x32e97 &&
                    test.args.at(0).AsInt() == 1026,
                "VCS inverted car upright signature");
    }
    {
        scm::CScriptVM vm(im);
        auto& pay = vm.StartNewScript(0x176b1);
        pay.m_aLocalVars[3] = 12500;
        auto page = vm.ReadCommand(pay);
        Require(page.op == COMMAND_ADD_PAGER_MESSAGE_WITH_NUMBER && page.args.size() == 5 &&
                    page.args[0].val.str == "EM_PAY" && page.args[1].AsInt() == 12500 &&
                    page.args[2].AsInt() == 100,
                "empire pager ABI");
        Require(vm.ReadCommand(vm.StartNewScript(0x41ef3, 7)).op == COMMAND_ADD_PAGER_MESSAGE &&
                    vm.ReadCommand(vm.StartNewScript(0x4579c, 7)).op == COMMAND_CLEAR_PAGER,
                "mission pager commands");
        CPager pager;
        Require(pager.AddMessage("Pay ~g~$~1~", 100, 1, page.args[1].AsInt()), "pager enqueue");
        Require(!pager.IsDisplayed(), "queued message is not yet on screen");
        Require(pager.Process(1000, false) && pager.Display() == std::string(14, ' '), "pager slide in");
        Require(pager.IsDisplayed(), "pager slide-in predicate");
        Require(!pager.Process(100, false) && pager.Display() == std::string(13, ' ') + "P", "pager lead");
        for (int i = 0; i < 130; ++i)
            pager.Process(10, false);
        Require(pager.Display() == "Pay $12500", "pager substitution and elapsed time");
        pager.AddMessage("B", 100, 1);
        pager.AddMessage("A", 100, 2);
        pager.Process(2400, false);
        Require(pager.Display() == "A" && pager.Count() == 3, "pager priority");
        pager.Process(100, false);
        Require(pager.Display() == "Pay $12500", "pager preemption");
        pager.Process(1000, false);
        pager.Process(2400, false);
        Require(pager.Display() == "B", "pager FIFO");
        pager.Process(100, true);
        Require(!pager.IsDisplayed() && pager.Display().empty() && pager.Count() == 1, "pager hidden");
        Require(!pager.Process(2400, false) && pager.Display() == "B", "pager redisplay without another beep");
        pager.Process(100, false);
        Require(!pager.Count() && pager.Display().empty(), "pager completion");
        for (unsigned i = 0; i < CPager::MaxMessages; ++i)
            Require(pager.AddMessage("item", 100, 1), "pager queue");
        Require(!pager.AddMessage("overflow", 100, 1) && !pager.AddMessage("~1~", 100, 2, 1) &&
                    pager.AddMessage("urgent", 100, 2) && pager.Count() == 8,
                "pager capacity");
        pager.ClearMessages();
        Require(!pager.Count() && pager.Display().empty(), "clear pager");
        Require(pager.IsDisplayed(), "pager remains on screen while sliding out");
        for (int frame = 0; frame < 200; ++frame)
            pager.Process(20, false);
        Require(!pager.IsDisplayed(), "pager fully retracted");
    }
    // Replay GAMHELP's actual timed call. A help box alone must not cancel
    // its wait, but a pager sliding into view must still interrupt the hint.
    for (bool interrupt : {false, true})
    {
        scm::CScriptVM vm(im);
        auto& hint = vm.StartNewScript(0x1ac88);
        const auto call = vm.ReadCommand(hint);
        Require(call.op == COMMAND_ARGS_037B && call.args.at(1).val.str == "H_HUD04", "timed hint call");
        const int duration = call.args.at(2).AsInt();
        CPager pager;
        bool shown = false, cleared = false;
        vm.m_Engine = [&](scm::CRunningScript& t, const scm::tScriptCommand& d)
        {
            switch (d.op)
            {
            case COMMAND_PRINT_HELP_FOREVER:
                Require(!shown && d.args[0].val.str == call.args[1].val.str, "timed hint start");
                shown = true;
                break;
            case COMMAND_CLEAR_HELP:
                cleared = true;
                break;
            case COMMAND_GET_GAME_TIMER:
                d.args[0].Set(i32(vm.m_nClock));
                break;
            case COMMAND_IS_CHAR_DEAD:
            case COMMAND_HAS_PLAYER_BEEN_ARRESTED:
                t.UpdateCompareFlag(false, d.neg);
                break;
            case COMMAND_IS_HELP_MESSAGE_BEING_DISPLAYED:
                Require(shown, "pager query before help");
                t.UpdateCompareFlag(pager.IsDisplayed(), d.neg);
                break;
            default:
                return false;
            }
            return true;
        };
        for (int count = 0; count < 50000 && !cleared; ++count)
        {
            if (vm.ProcessNextCommand(hint) != scm::CScriptVM::Yield)
                continue;
            vm.m_nClock += 10;
            if (interrupt && vm.m_nClock == 1000)
                pager.AddMessage("Page", 100, 1);
            pager.Process(10, false);
        }
        Require(shown && cleared && vm.m_nClock == (interrupt ? 1000 : duration), "GAMHELP timing");
        std::cout << "Verified timed help " << vm.m_nClock << " ms, pager=" << interrupt << "\n";
    }
    {
        scm::CScriptVM vm(im);
        auto& contact = vm.StartNewScript(0x2e8b8);
        contact.m_nBase = 7; // The caller reserves seven locals before entering the contact routine.
        auto& vars = contact.m_aLocalVars;
        vars[8].str = "JER_AXX";
        vars[9] = 2;
        Require(vm.ReadCommand(contact).op == COMMAND_GET_INTEGER_NUMBER_IN_STRING, "contact title command");
        Require(vm.ProcessNextCommand(contact) == scm::CScriptVM::Continue && vars[8].str == "JER_A02",
                "contact title did not include its mission number");
        auto title = vm.ReadCommand(contact);
        Require(title.op == COMMAND_PRINT_BIG && title.args[0].val.str == "JER_A02", "contact title handoff");
    }
    {
        scm::CScriptVM vm(im);
        auto& thread = vm.StartNewScript(0x43082, 7);
        auto sphere = vm.ReadCommand(thread);
        Require(sphere.op == COMMAND_ADD_SPHERE && sphere.args[3].AsFloat() == 5.f && sphere.args[4].index == 5373,
                "airport script sphere signature");
        thread.m_nCurrentIP = 0x43de0;
        Require(vm.ReadCommand(thread).args.back().AsInt() == 0, "airport uses an explicit sphere");
        thread.m_nCurrentIP = 0x4534a;
        auto locate = vm.ReadCommand(thread);
        Require(locate.op == COMMAND_LOCATE_CHAR_ANY_MEANS_2D && locate.args[3].AsFloat() == 10.f &&
                    locate.args.back().AsInt() == 1,
                "barracks locate flag");

        CScriptMarkers markers;
        const auto firstLight = markers.CreateCorona({100, {}, 1.f, 6, 0, 237, 130, 180});
        const auto secondLight = markers.CreateCorona({200, {}, 2.f, 6, 0, 10, 20, 30});
        Require(firstLight == 0 && secondLight == 1 && markers.Coronas().at(firstLight).green == 130,
                "permanent corona identity");
        markers.Release(100);
        Require(markers.Coronas().size() == 1 && markers.Coronas().contains(secondLight), "corona ownership");
        markers.DeleteCorona(secondLight);
        Require(markers.Coronas().empty(), "permanent corona deletion");
        const CVector origin{-1834.505f, -295.3244f, 13.2756f}, a{-1838.943f, -352.461f}, b{-1557.664f, -301.137f};
        const CVector fort{-1720.85f, -301.095f, 15.0618f};
        const CVector forward{0.f, 1.f, 0.f};
        Require(CVector{.35f, 1.f, 0.f}.IsInsideCone(forward, .9396f) &&
                    !CVector{.37f, 1.f, 0.f}.IsInsideCone(forward, .9396f) &&
                    !CVector{0.f, -1.f, 0.f}.IsInsideCone(forward, .9396f) &&
                    !CVector{}.IsInsideCone(forward, .9396f) && !forward.IsInsideCone({}, .9396f),
                "Seek ground probe facing threshold");
        CObject::tState prop;
        Require(!prop.IsDestroyed(0.f, 0x400, 0), "unmanaged object retained");
        prop.health = 10.f;
        Require(prop.IsDestroyed(0.f, 0x50600, 4) && !prop.IsDestroyed(2.f, 0x400, 0) &&
                    !prop.IsDestroyed(0.f, 0x200, 0) && !prop.IsDestroyed(0.f, 0x400, 1) &&
                    !prop.IsDestroyed(0.f, 0x400, 0x80),
                "script object destruction requires a broken, hidden and non-colliding prop");
        const CVector eye{180.f, -43.f, 3.f};
        Require(std::abs(eye.GetAngleBetweenPoints2D({181.f, -43.f}) - 90.f) < .001f &&
                    std::abs(eye.GetAngleBetweenPoints2D({179.f, -42.f}) + 135.f) < .001f &&
                    std::abs(eye.GetAngleBetweenPoints2D({180.f, -53.f})) < .001f &&
                    std::abs(eye.GetAngleBetweenPoints2D({190.f, -33.f}) - 135.f) < .001f,
                "03EE uses the displacement between points and signed degrees");
        Require(fort.IsWithinAngledArea(origin, a, b, 10) && fort.IsWithinAngledArea(origin, b, a, 10),
                "Fort Baxter marker missed by skew area");
        Require(!(fort + CVector{0, 10, 0}).IsWithinAngledArea(origin, a, b, 10) &&
                    !(fort + CVector{0, 0, 10}).IsWithinAngledArea(origin, a, b, 10) &&
                    !fort.IsWithinAngledArea(origin, a, a, 10),
                "invalid angled area match");
        const CVector point{20.f, -30.f, 14.f}, flat{20.f, -30.f, -1000.f};
        markers.AddBlip(1, 100, &point, 0);
        markers.AddBlip(2, 200, nullptr, 0);
        Require(markers.Collect(0).size() == 1 && markers.Collect(0).front().radius == 2.f, "destination default");
        markers.SetDisplay(1, 2);
        Require(markers.Collect(0).empty(), "radar-only objective");
        markers.SetDisplay(1, 3);
        markers.Highlight(100, flat, 10.f, 0);
        markers.Highlight(100, flat, 10.f, 0);
        const auto& active = markers.Collect(0);
        Require(active.size() == 1 && active.front().radius == 10.f && active.front().position.z == point.z,
                "2D objective must take height from blip and radius from locate");
        auto renderId = active.front().id;
        for (int i = 0; i < 8; ++i)
        {
            const auto& repeated = markers.Collect(0);
            Require(repeated.size() == 1 && repeated.front().radius == 10.f && repeated.front().id == renderId,
                    "render pass consumed the script marker");
        }
        markers.BeginFrame();
        markers.Highlight(100, flat, 10.f, 0);
        Require(markers.Collect(0).front().id == renderId, "unstable native pulse");
        markers.BeginFrame();
        Require(markers.Collect(0).front().radius == 2.f, "one-frame marker persisted");
        markers.AddNativeSphere(1, 100, point);
        markers.Highlight(100, flat, 10.f, 0);
        Require(markers.Collect(0).empty(), "duplicate explicit sphere");
        Require(markers.RemoveNativeSphere(1) && markers.Collect(0).empty(), "removed sphere resurrected");
        markers.AddNativeSphere(3, 100, point);
        markers.AddBlip(4, 100, &point, 0);
        Require(markers.Collect(0).empty(), "sphere before blip");
        markers.Highlight(100, {11, 12, 13}, 3.f, 0);
        int interior = markers.AddAreaSphere(200, point, 1.f, 110);
        auto released = markers.Release(100);
        Require(released.blips == std::vector<int>{1, 4} && released.spheres == std::vector<int>{3} &&
                    markers.Collect(0).empty(),
                "mission cleanup");
        Require(markers.HasBlip(2) && markers.Collect(110).size() == 1, "shared script marker lost");
        markers.RemoveAreaSphere(interior);
        Require(markers.Collect(110).empty(), "interior sphere persisted");
        markers.AddBlip(5, 300, &point, 0);
        markers.AddNativeSphere(3, 200, point);
        Require(markers.Collect(0).empty(), "overlapping native marker");
        markers.Release(200);
        Require(markers.Collect(0).size() == 1, "another thread suppressed the objective after cleanup");
        markers.AddBlip(5, 400, nullptr, 0);
        Require(markers.Collect(0).empty() && markers.RemoveBlip(5) && !markers.RemoveBlip(5),
                "reused blip handle");
        CScriptMarkers::tBlipStyle style{2};
        constexpr u32 textBlue = 0x2233ffff;
        Require(style.Resolve(true, textBlue) == textBlue && style.Resolve(false, textBlue) == textBlue,
                "blue objective must use the text palette");
        style.bright = false;
        Require(style.Resolve(false, textBlue) == 0x00007fff, "dim blue");
        style = {6};
        Require(style.Resolve(true, textBlue) == 0x1effffff && style.Resolve(false, textBlue) == 0x00ffffff,
                "cyan must not alias SA red");
        style = {5};
        Require(style.Resolve(true, textBlue) == 0xffa5c9ff && style.Resolve(false, textBlue) == 0xff00ffff,
                "title-specific pink");
        style = {0x12345678};
        Require(style.Resolve(true, textBlue) == 0x12345678, "packed blip colour");
        CScriptMarkers contacts;
        contacts.AddLcsPoint(7, 100, {20.f, -30.f, -100.f}, 1, CScriptMarkers::eLcsPoint::Contact);
        contacts.AddBlip(8, 100, nullptr, 0, &point);
        Require(contacts.Collect(1).empty(), "exterior contact in safehouse");
        const auto& outside = contacts.Collect(0);
        Require(outside.size() == 1 && outside.front().position.z == flat.z && outside.front().radius == 2.f,
                "LCS contact ground marker");
        const auto contactId = outside.front().id;
        Require(contacts.SetOnMission(true) == std::vector<int>{7} && contacts.HasBlip(7) &&
                    contacts.Collect(0).empty() && contacts.SetOnMission(true).empty(),
                "contact must hide once without losing its handle");
        Require(contacts.SetDisplay(7, 3) == 0 && contacts.SetDisplay(8, 3) == 3,
                "mission must mask contact radar only");
        contacts.AddLcsPoint(10, 100, point, 0, CScriptMarkers::eLcsPoint::Contact);
        Require(contacts.SetDisplay(10, 3) == 0 && contacts.SetDisplay(10, 1) == 0,
                "late contact appeared during mission");
        contacts.AddLcsPoint(11, 100, point, 0, CScriptMarkers::eLcsPoint::Contact);
        Require(contacts.RemoveBlip(11), "contact removal during mission");
        contacts.Highlight(200, point, 4.f, 0);
        Require(contacts.Collect(0).size() == 1 && contacts.Collect(0).front().radius == 4.f,
                "active objective hidden by contact");
        contacts.BeginFrame();
        Require(contacts.SetOnMission(false) == std::vector<int>{7} && contacts.RemoveBlip(10),
                "restore only surviving contacts with radar display requested");
        Require(contacts.Collect(0).size() == 1 && contacts.Collect(0).front().id == contactId,
                "contact did not resume after mission");
        for (int display = 0; display <= 3; ++display)
            Require(contacts.SetDisplay(7, display) == (display & 2) &&
                        contacts.Collect(0).size() == size_t(display & 1),
                    "contact display split between radar and cylinder");
        Require(contacts.SetDisplay(8, 3) == 3 && contacts.RemoveBlip(7) && contacts.Collect(0).empty(),
                "ordinary sprite or deleted contact produced a cylinder");
        contacts.AddLcsPoint(7, 100, point, 0, CScriptMarkers::eLcsPoint::Contact);
        Require(contacts.Collect(0).size() == 1 && contacts.Collect(0).front().position.z == point.z,
                "explicit contact altitude lost");
        contacts.Release(100);
        Require(contacts.Collect(0).empty(), "orphaned contact");
        contacts.AddLcsPoint(9, 200, point, 0, CScriptMarkers::eLcsPoint::Coordinate);
        Require(contacts.SetOnMission(true).empty(), "ordinary coordinates are not contacts");
        contacts.Highlight(300, {19.f, -30.f, 14.f}, 1.5f, 0);
        Require(contacts.Collect(0).size() == 1 && contacts.Collect(0).front().radius == 1.5f,
                "coordinate blip duplicated an offset entrance");
        contacts.BeginFrame();
        Require(contacts.Collect(0).empty(), "LCS coordinate invented a world marker");
        auto& race = contacts.Checkpoint(200, 0, point);
        race.checkpoint = true;
        race.radius = 3.f;
        contacts.BeginFrame();
        Require(contacts.Collect(0).size() == 1 && contacts.Collect(0).front().checkpoint,
                "LCS coordinate lost its explicit race checkpoint");
        CScriptMarkers transient;
        auto& checkpoint = transient.Checkpoint(100, 0, point);
        checkpoint.checkpoint = true;
        checkpoint.radius = 3.f;
        const auto checkpointId = checkpoint.id;
        Require(transient.Collect(0).size() == 1 && transient.Collect(0).front().id == checkpointId,
                "standalone checkpoint disappeared on redraw");
        transient.BeginFrame();
        Require(transient.Checkpoint(100, 0, point).id == checkpointId, "checkpoint ID changed on renewal");
        transient.BeginFrame();
        Require(transient.Collect(0).empty(), "expired checkpoint");
        CScriptMarkers targets;
        Require(!targets.IsEnemyTarget(12, 5, false) && targets.IsEnemyTarget(12, 5, true), "unmarked threat");
        targets.AddPedBlip(21, 5, 12);
        Require(targets.IsEnemyTarget(12, 5, false) && !targets.IsEnemyTarget(12, 9, true), "owner mismatch");
        targets.SetDisplay(21, 0);
        Require(!targets.IsEnemyTarget(12, 5, true), "hidden objective");
        targets.SetDisplay(21, 2);
        targets.AddPedBlip(22, 5, 12);
        targets.BlipStyle(22).colour = 2;
        Require(!targets.IsEnemyTarget(12, 5, true), "friendly overrides duplicate red marker");
        targets.AddPedBlip(22, 5, 12);
        Require(!targets.BlipStyle(22).colour, "recycled blip inherited a colour");
        targets.BlipStyle(22).colour = 0;
        Require(targets.IsEnemyTarget(12, 5, false), "target turned hostile");
        targets.RemoveBlip(22);
        targets.AddBlip(21, 6, nullptr, 0);
        Require(!targets.IsEnemyTarget(12, 5, false), "reused character blip");
        targets.AddPedBlip(21, 6, 12);
        targets.Release(6);
        Require(!targets.IsEnemyTarget(12, 6, false), "released target");
        CScriptMarkers radar;
        const CVector nearPoint{1.f, 0.f, 0.f}, edgePoint{3.f, 4.f, 0.f};
        radar.AddBlip(10, 100, &nearPoint, 110);
        radar.AddBlip(11, 100, &edgePoint, 110);
        Require(radar.MarkExteriorBlips({}, 5.f) == 1 && radar.Collect(0).size() == 1 &&
                    radar.Collect(110).size() == 1,
                "blip radius boundary");
        Require(radar.MarkExteriorBlips({}, 0.f) == 1 && radar.MarkExteriorBlips({}, 0.f) == 0 &&
                    radar.Collect(110).empty() && radar.Collect(0).size() == 2,
                "zero-radius blip classification");
        radar.Release(100);
        radar.AddBlip(11, 200, &nearPoint, 110);
        Require(radar.MarkExteriorBlips({}, 0.f) == 1 && radar.RemoveBlip(11),
                "blip classification survived reuse");
        std::cout << "Verified SCM objective flags, cylinder priority, display, area and lifetime\n";
    }
    scm::CScriptImage split;
    split.Load("build/sandbox/update/gtavcs/data", true);
    Require(split.m_Bytes.size() == 248547 && split.m_Segments.size() == 101, "resident size");
    Require(std::equal(split.m_Bytes.begin(), split.m_Bytes.end(), im.m_Bytes.begin()), "resident code");
    bool denied = false;
    try
    {
        split.Read<u8>(split.m_Offsets[7]);
    }
    catch (const std::runtime_error&)
    {
        denied = true;
    }
    Require(denied, "unmounted mission was readable");
    int reads = 0;
    split.m_OnSegment = [&](u32 id, u32 pos, u32 n, const std::string& hash)
    {
        Require(id == 7 && pos == 261174 && n == 23532 && hash.size() == 64, "wrong script range");
        reads++;
    };
    scm::CScriptVM mm(split);
    auto& main = mm.StartNewScript(0x7a96);
    Require(mm.ProcessNextCommand(main) == scm::CScriptVM::Yield && mm.m_Active.back()->m_nMissionId == 7,
            "mission launch");
    split.LoadMission(7);
    Require(reads == 1 && split.m_Segments[6].empty() && split.m_Segments[8].empty(), "non-demand load");
    Require(
        std::equal(split.m_Segments[7].begin(), split.m_Segments[7].end(), im.m_Bytes.begin() + im.m_Offsets[7]),
        "JER_A1 bytes");
    denied = false;
    try
    {
        split.Read<u32>(split.m_Offsets[8] - 2);
    }
    catch (const std::runtime_error&)
    {
        denied = true;
    }
    Require(denied, "cross-boundary read");
    split.m_Digests[0] ^= 1;
    denied = false;
    try
    {
        split.LoadMission(0);
    }
    catch (const std::runtime_error&)
    {
        denied = true;
    }
    Require(denied && split.m_Segments[0].empty(), "bad hash accepted");
    for (int ready : {0, 1})
    {
        scm::CScriptVM vm(im);
        auto& t = vm.StartNewScript(0x414aa, 7);
        t.m_aLocalVars[0].str = "query";
        for (int i = 0; i < 5; i++)
            vm.m_aScriptSpace[1542 + i] = 1;
        if (ready)
        {
            vm.m_aScriptSpace[1542] = 4;
            vm.m_aScriptSpace[1547].str = "query";
        }
        Require(vm.ReadCommand(t).op == 0x37a, "wrong predicate");
        for (int i = 0; i < 150; i++)
        {
            Require(vm.ProcessNextCommand(t) == scm::CScriptVM::Continue, "unexpected yield");
            if (t.m_Stack.empty())
                break;
        }
        Require(t.m_Stack.empty() && t.m_nBase == 0 && t.m_nCurrentIP == 0x414b5, "bad return frame");
        Require(t.m_bCondition == !ready, "037A must invert the audio-ready result");
        vm.ProcessNextCommand(t);
        Require(t.m_nCurrentIP == (ready ? 0x414e1 : 0x414bc), "bad load branch");
    }
    std::cout << "Verified both outcomes of 037A and nested 037B\n";
    // Exercise only the exterior preload routine with mock I/O. It must
    // yield at the first sampling wait. Nothing here can advance a game.
    scm::CScriptVM vm(im);
    auto& t = vm.StartNewScript(0x43ab4, 7);
    vm.m_aScriptSpace[5506] = 771;
    vm.m_aScriptSpace[5507] = 1027;
    int requests = 0;
    std::string key;
    vm.m_Engine = [&](scm::CRunningScript&, const scm::tScriptCommand& d)
    {
        switch (d.op)
        {
        case COMMAND_CLEAR_MISSION_AUDIO:
        case COMMAND_UNKNOWN_MISSION_AUDIO_SLOT_COMMAND_751F:
        case 0x4eb:
        case COMMAND_IS_CHAR_DEAD:
            return true;
        case COMMAND_GET_FREE_MISSION_AUDIO_SLOT:
            d.args[0].Set(requests);
            return true;
        case COMMAND_UNKNOWN_AUDIO_COMMAND_6363:
            Require(d.args.at(2).AsInt() == requests, "audio slot mismatch");
            key = d.args[0].val.str;
            requests++;
            return true;
        default:
            throw std::runtime_error("unexpected command " + std::to_string(d.op));
        }
    };
    for (int i = 0; i < 400; i++)
        if (vm.ProcessNextCommand(t) != scm::CScriptVM::Continue)
            break;
    Require(requests == 1 && key == "JERA1AA", "exterior cue lookup");
    Require(t.m_nWake == 0 && !t.m_bFinished, "wait for AUDIMON");
    std::cout << "Verified initial exterior preload\n";
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << "\n";
    return 1;
}
