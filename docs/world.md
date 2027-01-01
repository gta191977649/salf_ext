# VCS world and script regression tests

## Coordinates and interiors

`tools/city.py` reads models, collision, placements, attributes, and building swaps from the US PS2 disc. `tools/world_index.py` preserves source positions in the IPLs. Offline tests compare every XYZ in the four mounted IPLs with the original instance table. No height translation table is needed. Mission segments, coordinates, and save paths remain independent.

In the sandbox, `src/Platform/SA/Host.cpp` validates two scheduler sites at startup and bypasses SA's per-frame recovery of fallen pedestrians and vehicles. Missing collision can therefore let entities fall indefinitely. This leaves other installations and MTA untouched. Streaming uses private semaphores. A single lock protects completion notifications and registration of main-thread waits.

SA placement routines can replace Z values below −100 with outdoor ground height. For explicit coordinates between −1000 and −100 the adapter places the entity directly and uses the engine's model bottom distance. A Z value of −1000 retains automatic ground lookup. Position and ground queries return SA world coordinates. At the mall entrance the floor is near −200.866 and the character center near −199.866. The difference reflects standing height.

The source has 131 zones including the exterior and 117 building swaps. SA area allocation skips 13. Zones must be more than 1,200 meters apart to share an ID. On entry the runtime disables overlapping collision in other interiors and hides the shell specified by the original swap. It restores the flags on exit.

The 58 entrance pairs use `portals.xml` and `portal-coverage.json` from the local MTA-VCS conversion project to supply pairings, landing points, and shop furnishings. Models and destination areas come from the disc. Missing source spaces keep `MIATA` and `T2_01` through `T2_09` unmounted. Shared interiors remember the entry door.

When a pedestrian enters a trigger that the mission is checking, the original script takes priority. Automatic entry waits 200 ms and cancels if the landing point lacks reliable ground. Successful transitions block automatic re-entry for 1.5 seconds.

### Building swaps and room windows

The US VCS level swap table identifies a placement by its source matrix and records the original model at byte 12 and the replacement at byte 16. The native ASI converter retains both model IDs in the first 180 rows of `data/maps/buildings.dat`. Older rows omit the final original ID. The loader can match those records by placement and exclude other variants and LOD parents at the same origin.

Opcode `0482` can replace a building outdoors without changing the room. On a room change or exterior swap, visibility and collision are restored before suppressing inactive placements. A linked SA LOD parent is suppressed once all its children are hidden. On exit, verify both the view out of the windows and the return of the street facade. The VCS building light pass also limits nearby interior halo radius to 4% of the viewing distance to keep lamps from obscuring openings. This is a PC rendering adjustment. Fixed-size sprites and point light range are unchanged.

## Entrance markers

After SA updates its entrance manager and before it activates 3D markers, the plugin filters doors by area, camera, and entry route. Doors in view within 40 meters get a native yellow cone two meters above the floor. The marker and trigger share a position record. The same rules apply indoors and outdoors. Shared interiors show a single return arrow. Cutscenes, disabled control, and hidden HUD suppress the markers.

The world test captures near and far views for each direction. The checker matches the entrance ID, area, native submission log, and yellow pixels near the center. Other views may hide an arrow behind a character or building.

## Objects, LOD, and limits

The recorded MAINLA, BEACH, and MALL export contained 10,809 instances across four IPLs, with 6,877 buildings, 1,534 static objects, 280 movable objects, 2,118 breakable objects, 1,150 LOD links, and 212 water surfaces. The radar base used 64 original map tiles.

Physics records, damage, explosion flags, and debris distinguish buildings, ordinary objects, and breakables. Static objects with mass 99999 have separate records and use the building pool. Some objects reuse matching SA physics. Individual break effects still need verification. LOD matching considers model association, zone, time, and distance. Each parent and child shares an IPL with local row indices. Each file holds at most 3,500 entries. See [map definitions](map-definitions.md).

The source installation is `D:\Game\gtasa_clean`. The sandbox runs `D:\dev\salf_ext\build\sandbox\SASR.exe`. Its SALF.asi handles limits internally and warns against stacking another adjuster. `WORLD` log entries list building, active object, and dummy pool usage at load time. Separate visible entity, LOD, and SuperLOD peaks describe only the observed views.

## Test coverage

- `.\run.ps1 -WorldTest` pauses the VM after control returns. It places the player at each trigger and exercises actual door and landing checks, recording area, SA position, and collision in both directions. It waits 1.6 seconds at points below −100 and compares script handlers `0043` and `004D` with SA positions for the player and an underground vehicle. It cannot verify every floor or story unlock. After `WORLD_TEST end` run `python -B tools/check_world.py`. Results go to `build/world-test`.
- `.\run.ps1 -MissionTest` requests an opening skip, boards vehicles, assists swimming, and shortens travel using current objectives. The VM keeps running. The driver leaves mission variables, branches, comparisons, and rewards to the script. Full manual travel and uninterrupted opening playback require separate runs.
- `python -B tools/check_mission.py` reads the ISO again and checks hashes for MAIN.SCM, its resident section, and the segments used. It checks phases, cutscene assets, mission registration, reward, barracks ground inside and outside, and player control. The missing command list separates mission code from shared routines on the same thread. Counts cover only executed branches.
- Use `python -B tools/check_world.py --archived` or `python -B tools/check_mission.py --archived` to recheck archived runs. Ordinary launches leave test drivers disabled.
