# Liberty City Stories installation and runtime checks

## Player installation

See [Stories resource loading](resource-loading.md) for the editable load list, handling profiles and Mod Loader folder layout.

Place the local US PS2 SLUS-21423 image at `update\gtalcs\Grand Theft Auto - Liberty City Stories (USA).iso`. Start SALF and choose **Grand Theft Auto: Liberty City Stories** from New Game. The ASI uses the shipped `scripts\StoriesInstaller.exe` worker. The player needs no separate interpreter or command line. The menu accepts only the ISO. The development ZIP reader is isolated from this flow.

All converted title data and installation state live under `update\gtalcs`. The story test also prepares two bootstrap files, `SCR.SCM` and `TEXT.GXT`, in the sandbox profile under `MPACK/MPACK5`. SA checks these before switching worlds. They contain no LCS mission logic. The ASI checks the release and original script, starts the worker on a cold install, converts sound banks, verifies the complete inventory, and publishes the files. It asks before backing up and replacing conflicting files. Esc cancels preparation. The next installation can reuse verified stages. The original disc is read-only. A verified installation can start without reopening it.

Normal VCS and LCS menu selections use `CLoadingScreen::Begin`. A directory watch allows reuse within a session. On a fresh launch the loader checks the title receipt and file metadata, including size and NTFS change time. The LCS receipt is `.install/lcs.lst`. An unchanged installation skips the installer, archive scans and whole-package hashing. The script reader still checks the resident code and verifies each original mission segment when requested. Missing, changed or outdated resources return to the full installer. Use `ninja verify-lcs` for a read-only audit.

## Asset boundaries

| Output | Runtime contract |
|---|---|
| `data/main.scm`, `data/script/missions.sha256` | The resident code and 118 mission segments retain original bytes and addresses. [CScriptImage](../src/Scripts/ScriptImage.cpp) validates both Stories name tables and resolves negative model references. |
| `models/gta3.img`, `models/gta3.dir`, `.install/roster.tsv` | [CModelStore](../src/Streaming/ModelStore.cpp) looks up a name key or reads a positive disc slot and its texture dictionary. No SCM parsing takes place during archive reads. |
| `data/city.dat`, `data/maps`, regional IMG files | Per-region meshes and texture dictionaries, original instance transforms, visibility states, interior records, and streamed COL3 models remain available for inspection. |
| `data/lcworld.dat`, `models/lcworld.img` | A separate exterior set groups placements into 64-unit cells to fit SA building limits. The converter rebases collision geometry and triangulates oriented boxes. Exterior collision proxies support individual model changes and the adapter toggles grouped visual variants. Overlay deltas mount in SA area 13 with visibility controlled by the original swap group and state. Ferry node distances and speed intervals are stored in `data/maps/ferry.dat`. Interior coverage and individual mesh visibility remain incomplete. Empty SA node sectors leave original navigation data in the title's path tables. |
| `models/lcplayer.img`, `data/pedmodels.tsv`, `data/outfits.tsv` | Keep 16 player outfits, 93 indexed pedestrians and 57 named special characters separate from the cinematic cast. The installer expands 24-node skins into SA animation order once. |
| `models/lcparticle.txd` | The resident particle bank provides 117 textures, including both leaves and newspapers used by the shared rubbish renderer. |
| `anim`, `txd`, `models/radar.img` | Animation tracks, cutscene archives, frontend textures and 144 SA radar tiles. Unbound animation channels are retained separately. |
| `audio`, `text`, `data` | Original bank and stream records, decoded sound effects, English text, weather, water, zones, paths, vehicles, handling and weapons. Archive verification alone does not test playback or driving. |

## World and element bindings

The runtime splits each 64-unit cell by stream layer, render pass, time window, swap state and sector LOD membership. Revision 10 uses decoder stages `runtime17` and `host11`. Upgrade the sandbox with `ninja install build/check_assets.exe` and `build\check_assets.exe --install-lcs --repair` after closing it. Earlier verified packages can still load without the disc. Backup-and-repair requires the local SLUS-21423 image.

An optional matching `ninja build/StoriesMap.exe` worker in the sandbox's `scripts` directory allows the ASI to republish a verified revision 8 or 9 vehicle bank with the new map. It checks the cached vehicle archive and tables against the old receipt and compares the original clumps with their expected light attachments. New installations still require the full disc worker.

- SA allocates a complete D3D9 mip chain for mipmapped sector textures. The converter keeps the PS2 levels and extends the last supplied image to 1×1 with a box filter and premultiplied alpha. Single-level rasters keep their original non-mipmapped filter. This applies to the shared LCS map for all visual styles. SA-PC applies the LCS filter and wrap modes to converted sector materials while keeping native mip selection, lighting and alpha testing. Other materials retain the host settings.
- The LCS_SAMPLERS table supplies the signed TEX1 bias, original maximum mip level and U/V clamp flags per material. The LCS-PS2 building shader selects a mip using camera depth and the PS2 reference width of 640. Older packages without this table keep their host sampler. The GS and D3D9 implementations have different interpolation precision.
- The PS2 switches the active LVZ and IMG at `0x1FDBD8` and resolves a sector through the 46-row directory at `0x1FDF38`. SA uses a combined placement list. The converter compares copies across regions by pass, hours, rotation and scale, position, VIF data and decoded texture content. It prefers a region with both detail and LOD geometry, then a region with local collision. When an adjacent bank has an unconditional copy of a swapped building, the tagged source controls visibility. Distinct swap states remain independent.
- On US PS2 SLUS-21423, Ghidra shows that `0x2007B0` walks the selected sector's pass ranges in 80-byte steps and masks the instance identity to 15 bits. The native converter compares consecutive identities within passes 3 and 6 before flattening sectors. A candidate needs distinct resources, the same basis, matching origins within 0.00025 world units, disjoint sector sets and a closer observer sector for the first identity. For example, INDUST pass 6 places 1592/1781 and 1593/1782 on the same bend and 1598/1784 and 1599/1785 on the same straight. The straight uses 12 detail sectors and 55 distant sectors. Putting both resources in one atomic exposed coincident surfaces with different textures.
- The four banks contain 149 such pairs. Shared-bank filtering leaves 99 pairs, including 58 elevated track sections. SA selects between their separate models using page-local IPL links. SA's distance switch approximates the original sector boundary. The package regression checks both material sets in the mounted archive.
- Ordinary distant shells can replace several roads, walls and transparent passes. At `0x1FDF38` SLUS-21423 selects a row from Y in 86.6-unit steps and a column from X in 100-unit steps, with a half-column offset on odd rows. The native installer records exterior pass 1–6 membership on this 40 by 46 grid. The worker splits materials by observer membership before writing the DFF. The `LCS_SECTORS` table indexes 5,498 bitsets by material in `LCS_SAMPLERS` order. Zero selects SA-linked pairs and interior overlays. Both the plain and day/night building paths apply the masks. SA still controls streaming distance and frustum culling.
- Collision keeps its original cell origins in separate SA atomics so the physical draw-distance cap cannot hide opaque surfaces before their distant replacements appear. After compression to 1/128-unit coordinates the converter discards only zero-area triangles. The revision 10 cells contain 278,825 valid collision triangles and 1,207 spheres. The active list contains eight IPL pages, 4,454 cells and 99 local LOD links. Repair updates the stock pages and preserves custom directives.
- At `0x1FF9E0` the resource index at instance offset 2 selects the geometry before the instance swap table runs. A texture in a child sector does not control geometry using the same texture elsewhere. In INDUST, geometry 1144 of instance 805 contains the mansion floor. Its texture 1160 also occurs in a child of swap 12. The permanent room and windows share observer cells 834, 874 and 875.
- The PS2 checks geometry residency before the instance visibility table at `0x1FF9E0`. Both timed child resources and timed instances feed SA `tobj` entries. `0x1F8870` includes the opening hour and excludes the closing hour across midnight. The current export has 54 timed batches. A batch can contain multiple source instances.
- Physical script bindings and collision-only cells have zero rendered vertices, triangles and materials. COL3 remains authoritative. The empty atomic retains the frame name and any local 2DFX entries. The source archive and script remain unchanged.
- Within a placement cell, overlapping coplanar skins are compared across transparent and opaque geometry with the same swap and hours. Only matched batches use backface culling. Other sheets in those batches retain both windings. The 37 weapon models retain their separate defaults.

To check Portland, set `$env:STORIES_NATIVE_GRAPHICS='1'` and `$env:STORIES_SECTOR_TEST='1'`, then run `.\run.ps1 -Build -LcsStoryTest -GraphicsTest`. The assisted probe compares SA-PC frames, checks ground collision, captures the 20–04 window boundaries and returns to LCS-PS2 for frames 820032 through 820034. It uses fixed cameras, a forced clock and weather, and the normal intro skip input. Frames 820040 and 820041 show the same Portland street at 17:35 with LCS-PS2 and SA-PC. The probe checks 441 sphere positions per preset, verifies the ground and a solid building wall, then directs a test pedestrian across the former obstruction. Frames 820042 and 820043 repeat the PCSX2 junction and warehouse camera poses from frames 820036 and 820039 in SA-PC. These checks do not establish mission completion.

Frames 820044–820047 cover the mansion entrance, room and both sides of the observer boundary at X = 1300 under LCS-PS2. Frames 820048–820051 repeat the views under SA-PC. Run `python -B -m unittest discover -s tests -p test_stories_package.py` to verify the mounted archive, material counts, local IPL parents, collision and mansion masks.

Pool 2 contributes 2,750 separate placements. The installer reads 32-byte LCS object profiles and writes `data/object.dat`. It leaves 413 inert decorations as buildings and assigns 2,337 placements to the dummy pool. Each placement owns its collision without a duplicate static proxy. Models with a usable damaged atomic can switch to the damaged frame. Other destructive effects use SA smash behavior. Original debris and particle types remain incomplete.

`data/slots/models.tsv` maps the disc vehicle ID, live model and SA donor. `models/slots/gta3.img` retains the converted source members and adds bodies and textures for 62 car-class models, four boats and nine bikes. The live IDs are 27000 plus the source ID. Donors still supply collision and engine defaults. Trains, aircraft and the scheduled ferry need separate checks. The pedestrian and outfit tables under `data/slots` reference 166 independent models alongside the stock SA ped definitions. These counts establish package coverage. See [element checks](elements.md) for in-game tests.

The runtime reads the 256-entry LCS palette and the original pairs in `data/carcols.dat`. It maps each RGB value to an available SA palette entry, then supplies up to eight pairs to each independent vehicle model. The `LCS vehicle paint` log counts models, pairs and unavailable mappings. An unlisted model keeps its existing colors. Check resprays by comparing the actual primary and secondary paint indices before and after the garage operates.

## Native minimap and pause map

The installer reads 63 distinct radar textures from the regional archives. The native LCS grid spans -2000 to 2000 on each axis. Both games use 500-unit tiles. Add two rows and columns on each side when placing the LCS grid in the SA 12 by 12 grid. Preserve the original texels. Source tile 04 is absent and uses the same transparent water as tile 03. The decoder cache retains the source bank and `data/radar.tsv` records the original LVZ offsets.

The SLUS-21423 sprite bindings select 36 available textures from the resident dictionary. `data/lcsicons.tsv` records the original IDs, texture names, availability and English legend labels. `models/lcsicons.txd` contains only the selected radar textures. The SA radar and pause legend borrow them during drawing, then restore the host slots. Native SA HUD elements, text and layout remain in use. A missing sprite falls back to a generic marker with a diagnostic.

Run `python -B -m unittest tests.test_stories_package.PackageTests.test_lcs_radar` with the decoder cache present to compare the installed tile names and raster contents with the original conversion. During foreground play, check `RADAR dictionary=` and `RADAR draw=hud` in `build/lcs-runtime.log`. Open the native pause map separately to check legend text and waypoint placement.

For an assisted foreground HUD check, set `$env:STORIES_RADAR_TEST = '1'` before `.\run.ps1 -LcsStoryTest -Probe` and remove the variable immediately after launch. The probe sends Space through the sandbox input handler at scene start. Inspect `199999.bmp` and `200000.bmp` for road alignment, the player arrow, north and the vehicle marker. These frames cannot certify natural scene endings or mission progression.

For a foreground camera regression, leave `STORIES_RADAR_TEST` unset and set `$env:STORIES_LCS_TEST = 'camera'` before running `.\run.ps1 -LcsStoryTest -Probe -Strict`. This disables automatic mission travel. During a cutscene or a scripted pan, write `1 skip` in ASCII to `build/lcs-camera.txt` to capture the shot and send one Space press through the game input handler. Write a number from 0 to 99 without `skip` to sample again. The probe consumes each request and writes `672100.bmp` through `672199.bmp` under `build/sandbox/probe`. Match the `CAMERA` entries in `build/lcs-runtime.log` to the images. After a jump cut, both `pan` and `pending` should be zero. Check that fixed mode 15 gives way to follow mode 4 on foot and mode 18 in a car, including after leaving and re-entering. The `fade` value ranges from 0 for a clear view to 255 for full black. Clear `STORIES_LCS_TEST` after launch.

## Loading screens

Both titles use [CLoadingScreen](../src/Frontend/LoadingScreen.cpp) for the installer backdrop and the native SA splash draw calls. The LCS installer reads a verified `txd/loadsc1.txd`. A new installation prepares the texture stage before the large model and world banks. The signed-off inventory order is independent of the conversion order. During the game transition, slot zero uses `loadsc0`. Subsequent slots rotate through `loadsc1` to `loadsc3` from `update/gtalcs/txd`. VCS uses its own twelve textures and Mod Loader overrides. SALF retains the initial shared startup screen.

## Verification

Run the following commands from the project root with the local sandbox prepared.

```powershell
ninja all headers test test-stories
ninja install
.\run.ps1 -LcsInstallTest
ninja verify-lcs
```

The foreground test selects the normal menu row. Check `build/sandbox/host.log` for installation counts and the report path under `build/reports/lcs`. The strict startup checks the splash dictionary and loads a requested DFF and TXD through SA RenderWare. The first unsupported operation stops the session and restores temporary host state. F10 shows the trace and Esc returns to the menu.

The menu diagnostic stops at `CREATE_OBJECT_NO_OFFSET` (`02A0`) because it owns no world. For the separate foreground story test, close the diagnostic session and run the command below.

```powershell
.\run.ps1 -LcsStoryTest -Probe -Strict
```

The launcher selects LCS, reuses or prepares the installation and mounts the converted world. The original script requests the player model and creates the player. Inspect `build/lcs-runtime.log` and the matching PID in `build/sandbox/host.log`. A warm start logs `INSTALL ready title=LCS reuse=1` and goes straight to the game splash. The probe saves `620201.bmp` under `build/sandbox/probe`. Only a full installation or the explicit `-LcsInstallTest` diagnostic needs an installer backdrop (`610001.bmp`). Run `build/check_assets.exe --check-startup` with both title packages installed to measure the metadata path without opening the game.

The map converter limits collision-bearing IPL entries to a draw distance of 166. At the maximum SA slider value of 1.8 the effective distance stays below 300. Larger distances select `SetupBigBuilding`, which disables collision. Each merged collision model carries at most 128 spheres and 600 triangles. Extra parts retain the same IPL origin and remap their own vertex indices without moving the contact surfaces. Empty render-only parts may use a longer draw distance.

The scene manager reads camera samples, ANPK tracks, cast meshes, skin tags, GXT labels and stereo cutscene streams. The original script starts and clears each scene. Mission audio slots resolve the SLUS-21423 script labels through `audio/sfx/speech.tsv` and the converted PCM index. The 1,866 original records include aliases and duplicate keys. Lookup retains the first matching key. VAG recording names can differ from script labels. Headerless entries without a verified sample rate remain unsupported. Unsupported commands stop strict execution.

For SLUS-21423, the rigid frame callback at `0x00140908` adds the initial DFF frame translation to the sampled IFP displacement. The skinned callback at `0x0013FDA8` weights the rest translation by the remaining blend amount. Root motion moves the clump once. Check the telephone and handset against the sidewalk in `039000.bmp` and `042300.bmp`. LCS character rendering saves and restores the RenderWare cull mode around the model draw. Check clothing seams from both sides and confirm subsequent buildings keep their own render states.

Compare `199999.bmp` before movement and `200000.bmp` after movement with the `GROUND` and `MOVE` entries in the same log. Check the release frame and skip flag for each scene, the subsequent mission thread, the native control query and an actual position change with input. The startup control flag alone is insufficient. The probe requests a brief forward input only after handoff. It does not advance a mission or skip a scene.

Run the check while the matching story trace and host session are available. Set `$storyProcessId` to the process ID printed by the launcher. The check validates the original script digest, both scene releases, the native control readback, exterior collision, timing and horizontal movement. Inspect the captured frames separately for camera response and rendering.

```powershell
python -B -m tools.Validation.check_stories --story-pid $storyProcessId --handoff
```

The vehicle radio reads the ten LCS stations from `audio/music` and the fourteen bulletins from `audio/news`. The radio-off value is 10 for LCS and 9 for VCS. Resident opcode `0582` queues a bulletin by zero-based index. Check `RADIO news queued`, `RADIO start` and `RADIO active` separately to distinguish scheduling from playback. Decoder activity alone cannot verify mixing or sound quality.

The title-specific road and population settings do not establish live traffic. Some vehicle requests use SA chassis. LCS trains run on SA tracks. The dedicated ferry controller uses SA boats, deck collision and vehicle attachments. See [transit checks](traffic.md#assisted-transit-verification) for test setup and coverage. Bridge lights affect route availability. See [save checks](saves.md) for the LCS safehouse and reload procedure. Physical span movement, full mission completion and playback fidelity remain unverified.
