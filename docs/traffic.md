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

[CPathFind](../src/World/PathFind.cpp) keeps one graph per world. Land and
water occupy IDs 0 through 3078. Pedestrians start at 3079. Dynamic closures
use a separate bit per node. The VCS commands for opening and closing roads
update this graph. The propagation through nodes with fewer than three links
follows the US routines at `0x26A388`, `0x26A530` and `0x26AB80`. Signal groups
use the normal clock phases at `0x3132B0`, `0x313318` and `0x313450`.
The initial population records are copied to [CTheZones](../src/World/TheZones.cpp)
for the original script to modify. The time selection follows `0x368260`,
including the night thresholds in the transition hours.

[CPopulation](../src/World/Population.cpp) selects candidates from the outdoor
graph, requests the installed SA models asynchronously, checks ground or
water height and tracks ambient entities separately from mission handles.
Land traffic uses the route controller with the VCS lane targets. Boats use
the SA boat commands. Pedestrians receive walking, waiting, conversation
and flee tasks. Driver changes, passengers and script acquisition prevent
the ambient controller from deleting a vehicle under a new owner.
Entering an interior, losing player control or leaving the world clears
the controller's disposable population. A pending player restore delays
generation. There is no new save record or change to `MAIN.SCM`.

## Reproduction

Run these commands at the project root.

```powershell
.\run.ps1 -Build -Test -NoLaunch
python -B -m tools.Validation.check_traffic
.\run.ps1 -TrafficTest -WorldTest -BackgroundTest
```

The offline check compares all 22 tables with independent reads of the US disc.
It then uses a temporary directory containing only the traffic file and checks
seven invalid variants. The combined world test parks script execution after
the initial player handoff. It places the test player at two graph nodes,
samples movement for 22 seconds per site, enables boat generation for the
coastal sample, then clears the entities and restores the original switch.
Wait for `TRAFFIC_TEST end` in `build/runtime.log`. Preserve the log before a
new launch rotates it. The command `-TrafficTest` alone records passive samples
during normal play. The world sweep provides no mission completion evidence.

```powershell
python -B -m tools.Validation.observe_ps2_traffic --seconds 152 --confirm-boot
python -B -m tools.Validation.check_traffic_live build/runtime.log --observation build/traffic-ps2/<run>/observation.json
```

Replace `<run>` with the printed directory name. The reference tool launches
a private PCSX2 instance, verifies the executable, PID, PINE listener, serial
and CRC, and reads memory through PINE. With `--confirm-boot`, window-local
button events select the no-card boot option and advance startup until the
game clock starts. No memory card or savestate is loaded. The comparison uses
one byte per node for closures and all 24,120 bytes of the current population
table. Different game phases can change both values.

## Limits of the evidence

The cold table comparison, script-updated closure and population hashes, and
movement tests cover different properties. They do not establish tick-for-tick
AI parity. The simulation has its own random stream, model request timing,
lane placement, steering, pedestrian turn selection, chat and avoidance logic.
The signal model currently covers normal phases. Special weather, full group
and passenger behavior, gang combat, police tactics, roadblocks, rescue and
firefighting tasks and long-session save and reload behavior need further
implementation or testing. The dispatch hooks select service models and
route them toward reported incidents. They do not synthesize rescues,
extinguished fires or script completion.
