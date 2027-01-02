# San Andreas Stories Runtime traffic and population

## Liberty City Stories

The LCS PATHS directory supplies `roads.dat`, `ped.dat`, `edges.tsv`,
`lanes.bin` and `pedgrp.dat`. The shared SA adapter loads 64 sectors into
`ThePaths`. The original 2,196 vehicle nodes and 3,323 pedestrian nodes
remain available to script queries. SA receives 2,152 vehicle nodes and all
pedestrian nodes. Four isolated vehicle nodes and 40 with no drivable lane
are excluded from SA generation. There are 2,263 usable vehicle links, 346
signal-controlled approaches and 154 directed connections across vehicle
sector boundaries. The LCS records supply lane centers, directions, widths
and signal flags. Three bridge links follow the lift bridge state. Script
road closures remain independent of the bridge switch. After removing the
39 zero-lane pairs, the source graph has four connected vehicle components
of 2,131, 9, 8 and 4 nodes when ignoring travel direction. The pedestrian
graph has 244 directed connections across sector boundaries.

LCS zone commands supply day and night population groups, densities and
gang assignments. The adapter supplies nine civilian vehicle groups from
the installed vehicle definitions and caps zone targets at 16 cars and
25 pedestrians. SA owns spawning, lane selection, steering and pedestrian
tasks. The LCS graph has no navigable water lanes. Ferry behavior is
outside this road test.

### LCS drivers and passengers

The managed installer reads the 32-bit driving masks at offset `0x38` in
SLUS-21423 `CPedModelInfo` records. It checks that each mask fits SA's
16-bit field and stores 120 little-endian words indexed by source slot in
`.install/source/drivers-v1.dat`. Existing managed packages acquire this
file on startup with the ISO present. Without the file or disc, the game
retains the IDE masks. Run `ninja verify-vehicle-profiles` with the disc
to compare the installed masks with the original records.

At mount, the adapter fills empty driving masks for bound LCS pedestrians
and uses the LCS vehicle class for each ambient car. Nonzero IDE masks
take precedence. When outdoor population resumes, SA releases stale random
pedestrian slots if they still contain host models. The adapter keeps
references to LCS `taxi_d` (source 9) and `male01` (source 7) while the
world is mounted. Native taxi drivers use `taxi_d`. If SA cannot find
an eligible occupant, its civilian fallback resolves to the LCS
`male01` binding. Script actor creation uses a separate path.

### LCS rail and ferry service

The LCS installer decodes two rail paths, seven stops and five ferry boarding
points from the US PS2 image. The live world list selects them with
`#STORIES TRANSIT UPDATE\GTALCS\DATA\PATHS\TRANSIT.DAT`. The existing
`#STORIES FERRY UPDATE\GTALCS\DATA\MAPS\FERRY.DAT` entry selects the sea
route. Preserve both entries when maintaining a world list by hand.

The two rail lines use SA track slots 0 and 1 during the LCS session. The
elevated line has 168 points and three stops. The subway has 555 distinct
track entries and four stops. SA closes the loop without the repeated
endpoint. The LCS timetable drives six two-car sets. SA owns each CTrain,
interpolates its position and manages the passenger seats. Use the normal
enter/exit control beside a stopped carriage. Boarding and leaving use
instant SA seat transitions. Teardown releases the vehicles and restores
the original track arrays and random train switch. VCS roadblocks use the
marked two-link nodes in the original graph. LCS has no marked nodes in
the mounted road table, so the adapter samples open through roads, excluding
water and dead ends. Unloading restores the host list and activation state.

SA has no ferry class. The LCS CFerry controller follows the responsibilities
of [reLCS CFerry](https://github.com/stingziz0u/reLCS-PS3/blob/d464382/src/vehicles/Ferry.cpp).
It schedules two native SA boats, animates the gates, changes deck collision
and manages the loading positions. The LCS script controls service availability,
door commands, pausing, and trip skips. Vehicles drive over collision onto the
deck. Departure secures road vehicles already within its bounds. Arrival
releases them. An optional LCS save block preserves active service and its clock.

The SLUS-21423 train and ferry models have no static 2DFX records. Both
store headlights and taillights in the vehicle dummy table. The installer
restores the two named frames in each DFF. SA consumes train lights into the vehicle
structure. Boats retain both frames in the clump. The active model supplies positions for mirrored, attached SA
coronas, including replacement models. Only the first carriage displays white
headlights and only the last displays red tail lamps. The ferry uses both.
Headlight intensity, size and flare depend on the camera angle and distance.

The ferry uses the SA boat wake list and the same wake and spray particle
systems as the Jet Ski. Forward and reverse runs exchange the bow and stern.
LCS sound bank 0 supplies engine loop 17 at 12 kHz, water loop 18, horn 50
at 18 kHz and gate samples 183 and 184 at 22.05 kHz. CAESoundManager owns
the 3D voices. The engine and water ranges are 160 and 70 units. A docking
event within 200 units of the listener requests a single horn. Check
`SFX ferry=` and `SFX PS2` in the host log and `FERRY arrival` in the
runtime log. Submission and audible mix quality are separate checks.

### Assisted transit verification

Use the sandbox LCS resume fixture with the player at the safehouse. Run the
following from the project root in a dedicated PowerShell session.

```powershell
ninja install
$env:STORIES_LCS_TEST = 'camera'
$env:STORIES_TRANSIT_TEST = 'service'
.\run.ps1 -LcsStoryTest -Probe -Strict -SaveTest resume
```

Wait for a new `SAVE verify` in `build/lcs-runtime.log`. For the initial
safehouse fixture, trigger travel to its exit with the existing camera probe.

```powershell
Set-Content build/lcs-travel.txt '1145.44 -245.65 22.009' -Encoding ascii
Get-Content build/lcs-runtime.log -Wait | Select-String '^TRANSIT PASS|^HALT'
```

`service` runs the pedestrian and driver tests before rail travel so a
locked island's police response does not carry into the crossing. The
`TRANSIT lights` log reports registered lamp masks (3 means both sides).
`walk` uses a pedestrian task and a trip skip.
`rail` positions the observer at the first stop on each line, calls the same
boarding handler as the enter/exit control, and waits for the next scheduled
stop. `crossing` places a Kuruma on the pier, applies forward speed to board
and unload, and monitors the driver and attachment throughout a full crossing.
`ferry` uses a trip skip instead. `both` samples the two rail arrivals and
runs the vehicle skip. These are assisted mechanism checks. They do not
establish story unlock, mission completion, input binding or animation fidelity.

### LCS verification

```powershell
ninja all headers test
.\run.ps1 -LcsStoryTest -TrafficTest -Probe -Strict
python -B -m tools.Validation.check_traffic_live build/lcs-runtime.log
```

Use `-SaveTest resume` with an existing sandbox save to sample ordinary
play after the opening. Wait for outdoor traffic before running the checker.
The probe observes the active world. The checker identifies the game by
the script digest and requires native node counts, mapped cruise vehicles,
valid lane choices, link changes and measured movement by cars and walkers.
For stock managed packages it also checks walker and occupant bindings,
civilian driving masks and sampled taxi drivers. In `TRAFFIC_SAMPLE car`,
`seats` lists ambient occupants as `seat:hostModel`. Seat zero is the driver.
Check the reported taxi driver count before claiming taxi coverage.
The unit test checks the graph when the LCS pedestrian groups are installed.
Neither test certifies mission completion or exact PS2 traffic timing.

## VCS installation and lifetime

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

## Ambient aircraft

The native installer writes `.install/source/flight-v1.dat` under each
title's root and fills a missing file on publication with the source disc
present. A read-only session can load the same data directly from the disc.
An older installation with neither source has no ambient aircraft until
the disc is mounted again. Scripted vehicles use their existing commands.

| US PS2 source | LCS SLUS_214.23 | VCS SLUS_215.90 |
| --- | --- | --- |
| GAME.DTZ flight pointer and node count | 0xD0, 105 | 0xD8, 260 |
| Plane constructor model operand | 0x261C74, 200 | 0x22D14C, 280 |
| Timetable and pose | 0x261D10, 0x261F10 | 0x22D1F8, 0x22D418 |
| Wanted helicopter count | 0x2F4EE8 | 0x3AAE58 |
| Police helicopter model operand | 0x256B6C, 199 | 0x2EA0AC, 261 |

Three aircraft share the original five motion intervals and a 524288 ms
cycle. Each aircraft uses its title's model binding. The SA flyby generator
and its independent sky trails are bypassed during Stories sessions. LCS
registers a trail above 100 units using the corresponding aircraft slot.
VCS opcode `0534` at 0x3D9320 suspends the service when its operand is zero.
Re-enabling it resumes the timetable at the current game time.

World startup and shutdown clear trails and the previous dispatch deadline.
SA clears helicopter references on restart but keeps the deadline even
when the game clock restarts. LCS initializes this timer at 0x25609C.

The wanted dispatcher retains SA flight AI and requests at most one
police helicopter at three through six stars. Constructor substitution
applies only to that dispatcher. The PS2 passenger plane initialization
does not establish an additional civilian helicopter schedule.

For an assisted test, set `STORIES_AIR_TEST=1` and `STORIES_EXIT_TEST=1`
and run `.\run.ps1 -Build -SwitchTest LCS -BackgroundTest`. The probe
skips intros by input, temporarily enables damage protection and changes
the wanted level. It repeats the request if a script clears the stars
and reports the count in `repeats`. Check `AIR TEST` for each leg, the active model and
element bindings, motion when enabled, suspension when requested by SCM,
and the absence of a second helicopter after the next dispatch interval.
This exercise does not establish visual parity or mission completion.

## Wanted response

SA 1.0 US owns crime reporting, pursuit limits, police backoff, roadblock
probability and driving tasks. The dedicated response in
`CCarCtrl::GenerateOneRandomCar` prefers a patrol car for blocking and
ramming. Motorcycle patrols remain eligible for ambient traffic and as a
fallback while the sedan loads. A second pursuit task for the same officer
reuses its existing `CWanted` entry. SA's original registration at
`0x563060` otherwise consumes another slot and removal frees only one.
When the level rises above one star, a pursuing ambient officer still
holding a nightstick can select an available shotgun or pistol. The
adapter leaves other weapons and script-created officers alone.

Regional defaults do not cover the hard-coded service models in
`CStreaming::StreamVehiclesAndPeds`, `CCarCtrl::ChoosePoliceCarModel`,
`CRoadBlocks`, `CCopPed` and `CHeli`. Traffic mount binds their model IDs
and streaming checks to the same title slots, including the police aircraft
from the flight profile. Unmount restores the original SA or SALF instructions.

For an assisted response check, set `STORIES_WANTED_TEST=1` and
`STORIES_EXIT_TEST=1` and run `.\run.ps1 -Build -SwitchTest LCS -BackgroundTest`.
The probe skips intros, protects the player, supplies a locked test car,
raises the star limit, requests levels 1 through 6 and moves across road
nodes. If no one-star officer draws a nightstick, the probe selects a
pursuer's existing nightstick once and logs the assisted setup. It leaves
weapon reselection, the 90 m crossing test, random draws and dispatch to SA.
Check `WANTED TEST` and `WANTED end` in the host log. Shots count observed
clip decreases, contacts count samples with a police vehicle as damage
source, and blocks count distinct vehicles awaiting roadblock officers.
These counts depend on the route and RNG. A repeated star request can
reflect a mission clearing the wanted level. This test does not verify
natural crime escalation or mission completion.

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
