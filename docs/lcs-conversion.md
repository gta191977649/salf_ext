# Liberty City Stories installation and runtime checks

## Player installation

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
| `anim`, `txd`, `models/radar.img` | Animation tracks, cutscene archives, frontend textures and original radar tiles. Unbound animation channels are retained separately. The source provides 63 radar tiles. |
| `audio`, `text`, `data` | Original bank and stream records, decoded sound effects, English text, weather, water, zones, paths, vehicles, handling and weapons. Archive verification alone does not test playback or driving. |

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

The scene manager reads camera samples, ANPK tracks, cast meshes, skin tags, GXT labels and stereo cutscene streams. The original script starts and clears each scene. Mission audio slots resolve bank 2 names through the original SDT and the converted PCM index. Unsupported commands stop strict execution.

For SLUS-21423, the rigid frame callback at `0x00140908` adds the initial DFF frame translation to the sampled IFP displacement. The skinned callback at `0x0013FDA8` weights the rest translation by the remaining blend amount. Root motion moves the clump once. Check the telephone and handset against the sidewalk in `039000.bmp` and `042300.bmp`. LCS character rendering saves and restores the RenderWare cull mode around the model draw. Check clothing seams from both sides and confirm subsequent buildings keep their own render states.

Compare `199999.bmp` before movement and `200000.bmp` after movement with the `GROUND` and `MOVE` entries in the same log. Check the release frame and skip flag for each scene, the subsequent mission thread, the native control query and an actual position change with input. The startup control flag alone is insufficient. The probe requests a brief forward input only after handoff. It does not advance a mission or skip a scene.

Run the check while the matching story trace and host session are available. Set `$storyProcessId` to the process ID printed by the launcher. The check validates the original script digest, both scene releases, the native control readback, exterior collision, timing and horizontal movement. Inspect the captured frames separately for camera response and rendering.

```powershell
python -B -m tools.Validation.check_stories --story-pid $storyProcessId --handoff
```

The title-specific road and population settings do not establish live traffic. Some vehicle requests use SA chassis. Ferry rendering follows the disc timetable. Boarding and collision behavior need separate verification. Bridge lights affect route availability. Physical span movement, LCS save support, full mission completion and playback fidelity remain unverified.
