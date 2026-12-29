# VCS traffic and population

## Installation and lifetime

The US PS2 image is needed for initial conversion and repair. The game opens
`update/gtavcs/data/paths/traffic.dat` once per VCS world. A verified Core 15
installation that predates this file can be extended by the installer. The
installer checks the earlier receipt before staging the missing output and
publishes the new receipt last. Keep the ISO until the installer reports success.
A standalone graph load needs neither a mounted disc nor a PS2 executable.
The two older text exports remain available for tools that inspect the previous
road and pedestrian lists.

[TrafficConverter.cpp](../src/Installer/TrafficConverter.cpp) uses the same
resource layout as the g3DTZ Leeds loader. The parser checks the SHA-256 of
`PS2/GAME.DTZ` before decompression. [ResourceImage.cpp](../src/Installer/ResourceImage.cpp)
reads the 32-byte chunk header and verifies the relocation table. A pointer
field must have a relocation entry and its target span must fit the data
region. The shared decompressed image remains immutable. The root structure
starts at byte 32. Its first field is `pThePaths`. The converter also reads
the model table, vehicle classes, population zones, pedestrian groups, types
and statistics. The verified US `SLUS_215.90` supplies the spawn thresholds,
limits and density multipliers.

## Binary format

The version 1 file has a 16-byte header with the magic `VCTF`, a little-endian
32-bit version and the eight bytes `US\0` followed by `21590`. Each section
has a four-byte tag and a little-endian unsigned 32-bit payload length.
The file ends with the lowercase 64-byte ASCII SHA-256 of the header and
sections. [TrafficData.cpp](../src/World/TrafficData.cpp) validates the exact
order, sizes, checksum, graph bounds, lane pairs, population references and
profile ranges before exposing data to the world. The US version occupies
204,652 bytes.

| Tags in file order | Contents |
| --- | --- |
| `NODE LINK COST` | 8,387 original 10-byte nodes, 17,652 directed connections and byte costs |
| `LANE LIDX` | 3,177 lane records and 6,354 link-to-lane indices |
| `ZONE INFO` | 168 population boxes with day and night indices, 335 records of 36 unsigned words |
| `CARS SIZE RATE` | 13 vehicle classes, group sizes, frequency and rating for 111 vehicle models |
| `PEDS TYPE DRIV` | 71 groups of 16 slots, type IDs and driver masks indexed by original model ID |
| `STAT SIDX RELS` | 42 profiles, their model references and 23 relationship records |
| `GATE PLIM ILIM CLIM CMUL PMUL` | Spawn thresholds, outdoor and interior pedestrian limits, car limit, car and pedestrian multipliers |

## Runtime behavior

[CPathFind](../src/World/PathFind.cpp) keeps the PS2 node IDs for script
queries and road switches. Land and water occupy IDs 0 through 3078.
Pedestrians start at 3079. Switches propagate through low-degree nodes
following the US routines at `0x26A388`, `0x26A530` and `0x26AB80`.
[CTheZones](../src/World/TheZones.cpp) keeps the script-editable population
records and selects the hourly mix using the thresholds from `0x368260`.

[CPathNetwork](../src/Platform/SA/PathNetwork.cpp) builds 64 exterior sectors
with 750 m sides in memory. It preserves eighth-unit coordinates and expands
the PS2 height. Each sector stores vehicles first, then pedestrians. Link
directions, lane counts and the signal approach follow SA's ordering of
sector and local node IDs. The US graph has 58 links whose order changes.
Removing 34 pairs with no lanes in either direction leaves 3,143 navigation
records, 6,286 directed vehicle connections and 11,298 pedestrian connections.
The 35 vehicle nodes left without any usable link stay in the PS2 graph for
script queries. The SA sectors contain 8,352 nodes, each with at least one
link, so native random link selection can safely use the degree as a divisor.
The adapter recomputes connected components and preserves crossings, roadblock
flags, dead ends, water flags, widths and link costs.

[CTraffic](../src/Platform/SA/Traffic.cpp) checks the SA and SALF bindings
before calling the native path stream loader. The VCS world keeps all sectors
resident and suppresses duplicate scene requests for those path slots. The
adapter sets the host lane spacing to 5 m and adjusts its width coefficient.
Two-way traffic starts 2.5 m plus the median half-width from the centreline.
One-way lanes are centred across the link. No world translation is applied.
The adapter mirrors script closures and the boat switch into SA and releases
its own sectors, callbacks and saved settings on teardown.

[CPopulation](../src/World/Population.cpp) passes the current zone, clock and
script gang assignments to SA. The adapter maps civilian vehicles, boats,
pedestrian types, driving masks, statistics indices, service defaults and
nine gang groups into the native tables. It derives weights from successive
PS2 cumulative thresholds. SA shares a gang strength across pedestrians and
cars and uses a single exterior zone here. The active VCS record supplies
the native time slots and category targets. SA controls model streaming,
ambient spawning, driving, lights, pedestrian tasks and removal. Scripted
road destinations use SA car missions. VCS coordinate queries retain access
to the original graph. The script image and save layout are unchanged.

### Scripted placement and parking

Both coordinate commands in SLUS-21590 call `0x3D0C80`. Automobile teleport
at `0x1402D8` resets the rotation before rejoining a route. SA retains the
old basis on these coordinate commands, so `CWorld::PlaceVehicle` supplies
the identity quaternion during placement. Later heading commands still take
effect. SA owns steering, braking, contact and route selection throughout
the drive. In particular, both the PS2 and SA can use direct driving when
fewer than two path nodes remain.

The VCS and LCS generator instructions share a handler. It resolves the
title's model ID and calls the SA factory with population limits enabled.
SA's script command would exempt every such vehicle. The native budget
allows five parked cars by day and ten at night, compared with the ten-car
limit in the Stories games. This is a host difference. The camera must also
have a valid field of view before streaming evaluates generator distances.

To check the convoy, run `.\run.ps1 -MenuTest -Strict -VerifyCommands -Probe`.
Allow the drive to finish, then run
`python -B -m tools.Validation.check_wheels`. Compare `ROUTE second=` in
`build/runtime.log` with the numbered frames in `build/sandbox/probe`.
Check movement through the entrance and the stop in the final exterior shot.
The wheel test detects sustained slip but cannot establish the final position
or prove mission completion.

## Reproduction

Run these commands at the project root.

```powershell
ninja all headers
ninja test
python -B -m tools.Validation.check_traffic
.\run.ps1 -Build -TrafficTest -WorldTest
```

The offline check compares all 22 tables with independent reads of the US
disc. It also loads the traffic file in isolation and rejects seven damaged
variants. The foreground world test requests an opening skip, parks the VM
after player handoff, moves the player between test sites and enables boats
for the coastal samples. It clears the previous area between sites, suspends
traffic and restores the boat switch at the end. Wait for `TRAFFIC_TEST end`
in `build/runtime.log` and preserve the log before another launch. Use
`-TrafficTest` alone for passive sampling in ordinary play. The sweep is an
assisted diagnostic and supplies no mission completion evidence.

```powershell
python -B -m tools.Validation.observe_ps2_traffic --seconds 152 --confirm-boot
python -B -m tools.Validation.check_traffic_live build/runtime.log --observation build/traffic-ps2/<run>/observation.json
```

Replace `<run>` with the printed directory name. The reference tool starts a
private PCSX2 instance, verifies its executable, PID, PINE listener, serial
and CRC, then reads memory through PINE. With `--confirm-boot`, window-local
button events select the no-card boot option and advance startup until the
game clock starts. The comparison covers one byte per node for closures and
all 24,120 bytes of the population table at the same world phase.

## Limits of the evidence

The live checker maps sampled SA addresses back to the installed PS2
tables. It checks incoming and outgoing cruise directions, lane ranges,
gang roles and displacement. It measures lateral error only between adjacent
link midpoints on nearly straight, constant-width roads. A sampled turn
choice describes the planned route. It cannot establish wheel clearance
through the whole corner. The US lane records contain no separate list of
forbidden incoming and outgoing turn pairs. SA chooses turns and handles
fallbacks using the available topology and lanes.

SA uses its own random stream, vehicle physics, pedestrian tasks and traffic
light timing. Matching PS2 tables and sampled movements cannot establish
frame-by-frame parity. Emergency response, combat, all nine gangs in every
district, interior transitions and extended save and reload sessions need
separate behavioral checks.
