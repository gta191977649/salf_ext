# VCS installation from a PS2 disc image

This design describes the intended player experience and acceptance criteria. The [current development build](architecture.md#development-environment) still requires external converters for part of the asset pack. See [installed assets](pc-assets.md) for the current sandbox procedure.

## Player directory layout

The proposed player installation uses `D:\Game\gtasa_clean\update\gtavcs\Grand Theft Auto - Vice City Stories (USA).iso`. The player supplies the US PS2 image, selects VCS in SALF, and removes the image after successful conversion. The installed files follow the VC directory layout. Mods follow the per-title rules in lines 42–50 of the SALF 1.0.0 readme, extended with a fourth directory.

```text
gtasa_clean\
├─ update\
│  ├─ gtavc\                  Original VC files
│  └─ gtavcs\                 VCS image and converted base files
│     ├─ Grand Theft Auto - Vice City Stories (USA).iso           Removable after installation
│     ├─ data\main.scm        Original PS2 bytecode and mission segments
│     └─ models\              Base IMG archives
└─ modloader\
   └─ My Mod\                 Player-selected name
      ├─ gta3\                GTA III only
      ├─ gtavc\               VC only
      ├─ gtasa\               SA only
      └─ gtavcs\              VCS only
```

A VCS-only mod needs just its `gtavcs` subdirectory.

## Requirements

- Target `SLUS-21590 v1.00` first. Verify scripts, asset indices, and cache compatibility separately for each additional release.
- Start conversion only when the player selects VCS. Keep startup and other titles independent of the VCS installer.
- Run disc reads, conversion, packaging, and verification in batches inside the 32-bit ASI. Keep the same `gta_sa.exe` process and game window throughout. The player should need no external converter or command prompt.
- Support repeated New Game transitions between SA, GTA III, VC, and VCS. Release the previous title's resources and isolate maps, models, animations, audio, scripts, and saves.
- Keep the development copy at `D:\dev\salf_ext\build\sandbox\update\gtavcs\` separate from VC. Use `D:\Game\gtasa_clean\update\gtavc\` as the layout reference.
- Show the conversion stage on SA's native full-screen loading screen with VCS artwork, SA fonts, and a progress bar. Keep input responsive while the game clock is paused.
- Preserve the paused session until installation and preflight checks succeed and the player confirms a new game. On cancellation or failure, retain unsaved progress. Keep any completed installation if the player cancels at confirmation.
- Resume automatically on the next selection. Validate the image, converter version, and completed outputs. Recompute progress from verified work and rebuild only affected stages.
- Load installed data without the image. Request the image again only for reconversion. Repair affected files and required indices without keeping a full duplicate installation.
- Keep base assets in `update\gtavcs\`. Use optional Mod Loader settings for enabling, disabling, and prioritizing overrides under `modloader\<mod name>\gtavcs\`. Installation, resume, repair, and upgrades must leave player mods intact.
- Execute the original `MAIN.SCM` and its mission segments through the VCS VM. Preserve bytecode and let original opcodes determine mission flow.

## Initial findings

These observations describe the system when the plan was drafted. They explain the checks required before removing development dependencies.

- SALF 1.0.0 listed three titles. Its bundled files exposed no documented fourth-title registration interface. The original [host](../src/Platform/SA/Host.cpp) selected MPACK4 on frontend frame five and expected it before loading defaults or the world. The extension needs a point between menu selection and world loading to activate VCS.
- The original [session](../src/Core/Game.cpp) initialized once per process. Packaging replaced `anim\ped.ifp` and `data\object.dat` in the sandbox. Repeated transitions require title-specific paths and complete teardown and initialization.
- The SA reference draws the startup menu through `FrontendIdle` and the pause menu through `Idle → RenderMenus`. Starting a game resets audio, clears map targets, and initiates loading. Finish preflight before those actions and verify SALF's callback order.
- VC used `anim`, `audio`, `data`, `models`, `movies`, `text`, and `txd`. Keep `data\main.scm` whole so the [VM](../src/Scripts/Script.cpp) can use the original mission table. The [disc reader](../tools/disc.py) verified the local US boot executable and script.
- [Preparation](../run.ps1) runs nine Python stages before building. The [city converter](../tools/city.py) held about 581 MiB of source data before decompression, output buffers, or the paused world. [Cutscenes](../tools/cutscenes.py) also used an external audio tool. Measure peak memory for in-process batches.
- Early [startup checks](../tools/mission_pack.py) and [radio playback](../src/Audio/Audio.cpp) accessed the ISO. The nine streams listed in `audio/radio.tsv` occupied about 1.01 GB in source encoding. Store them locally and rebuild the index.
- [Vehicle conversion](../tools/roster.py) used MTA-VCS bodies, collision, shared textures, and part bindings. [Interior generation](../tools/world_index.py) also used external inputs. Trace each dependency before accepting an image-only build.
- Both inspected installations contained `modloader\.data\plugins\salf\salf.modloader.dll` but lacked `modloader.asi`. The bundled instructions described three titles. Verify the fourth directory with a working Mod Loader installation.
- DFF and TXD names can differ. In `data\vehicles.ide`, `landstal` uses `vcs200`. [Facial animation](../src/Animation/FacialAnimation.cpp) also depends on mesh vertex count and order.
- [Player and base](../tools/player_assets.py), [cutscenes](../tools/cutscenes.py), and [city assets](../tools/city.py) already had staged reuse. Extend output validation to models and textures and avoid unnecessary indexing and repacking.

## Proposed installer

Use a VCS background with the native loading screen. This example illustrates the information hierarchy.

```text
         VICE CITY STORIES

      Converting vehicle models
       ████████████░░░░░░░░  60%

             Esc  Cancel
```

All paths below are relative to `update\gtavcs\`. Choose formats supported by SA and the VCS VM.

| Path | Purpose |
|---|---|
| `Grand Theft Auto - Vice City Stories (USA).iso` | US image used during installation, resume, and reconversion |
| `data\main.scm` | Original script and embedded mission table |
| `data\gta_vcs.dat`, `data\maps\` | Load list, definitions, placements, interiors, and entrances |
| `models\` | Models, textures, indices, and collision |
| `anim\`, `audio\` | Character and scene animation, dialogue, effects, and radio |
| `text\`, `txd\`, `movies\` | Text, frontend textures, and available video |

An ASI worker should read the image on demand and stream regions, models, and audio blocks to disk. The main thread handles input, progress rendering, and the final switch. Write to a private staging directory and validate outputs before replacing mounted or shared resources. Load only published files during play.

Index region relationships first to preserve cross-region LODs. Convert individual vehicles or groups sharing textures. Stream one station at a time and rebuild the local index. Audit fatal converter exits so a damaged model can cancel installation safely.

The US image contains `SPLASH\LOADSC0.XTX` through `LOADSC11.XTX`. Decode a background early, check aspect ratio, and provide a fallback on decode failure. Feed measured conversion progress to SA's drawing code independently of its fixed startup block count.

## Mod Loader and repair

Test SALF's existing dispatch with Mod Loader enabled. If needed, add a separate adapter for `gtavcs` while preserving the three existing titles. Base installation and play must work without Mod Loader.

Resolve `landstal.dff` and `vcs200.txd` independently using the installed IDE and IMG indices. Fall back to the original for each absent override. Use the effective file selected by Mod Loader, preserve the IMG, and release overrides, caches, and handles on exit.

Expose the selected source through F10. Log the mod, file, and cause for incompatible skeletons, textures, or models. Fall back safely where possible. Check base integrity independently so a mod can neither hide a missing required file nor trigger ISO repair by failing.

When the player restores the ISO, compare it with the installation record and reuse the progress screen. Stage only affected base files. Replace archives together with their indices after validation. Obtain confirmation and back up manually edited base files before replacement. Stop if backup fails. Preserve original files and reusable work after cancellation or failure. Rebuild indices locally when possible.

## Switching from a running game

For a paused VC mission, complete installation and preflight before showing one native New Game prompt. Preserve the mission, audio, and map until confirmation.

| Event | Expected result |
|---|---|
| Installation cancelled, failed, or rejected at preflight | Return to the VC pause menu and resume the mission. |
| Installation succeeds and the player declines the new game | Keep the installation and VC progress. Skip conversion next time. |
| Player confirms | End VC once and load VCS in the same process. |
| VCS fails after VC teardown | Release partial mounts, report the cause, and return to SALF. Unsaved VC progress may be lost. |

At the startup menu there is no running session. Enter VCS directly after successful installation.

## Acceptance tests

1. Start with the game, SALF, the extension, and the verified US image. Check that installation runs without subprocesses, Python, compilers, Sanny Builder, MTA-VCS, or manual scripts.
2. Measure peak memory during map, vehicle, and audio conversion with a game paused. Simulate low memory and verify safe cancellation and reuse of completed stages.
3. Track the process ID through installation and the first playable frame. Start each other title and verify its assets and saves.
4. Check stages, progress, and cancellation from both the startup and pause menus while the game clock is stopped.
5. Cancel during a paused VC mission and repeat with insufficient disk space. Verify position, objectives, markers, and audio on return. Also cancel from startup.
6. Decline confirmation after installation. Resume VC, select VCS again, and confirm. Check that conversion is skipped, VC ends once, and the opening runs in the same process.
7. Interrupt after map conversion. Check reuse after restarting, corrupt one staged file, and compare repaired outputs with an uninterrupted installation.
8. Cover all 12 directed title transitions. Repeat VC → VCS → SA → GTA III → VCS and check the map, character animation, radio shutdown, scripts, and save ownership.
9. Remove the ISO and restart. Check local script loading, the first segment, dialogue, radio, and tuning without disc access or another installation prompt.
10. Compare the installed script byte for byte with the disc and verify the table and segments. With the ISO removed, play and skip the opening in separate runs. Check actors, vehicles, dialogue, faces, and control. Simulate player input and verify the original success branch in F10.
11. Test with and without Mod Loader. Override a vehicle DFF and TXD under `modloader\My Mod\gtavcs\`. Place same-named overrides in other titles, switch repeatedly, disable the mod, and verify the original IMG digest throughout.
12. Change priority between competing mods and inspect the effective file and log. Identify an incompatible mod without initiating ISO repair.
13. With a vehicle mod active, move a required base map archive to a test backup. Check the missing path and ISO prompt. Cancel, try an incorrect version, then supply the correct disc. Only the last case should rebuild the archive and required indices. Remove the image, reload, and check that unrelated base files and mods are unchanged.
14. Inject failures before confirmation and after unloading the previous title. Verify continuation in the first case and cleanup, menu recovery, and a new title launch in the second.
15. Convert a complete vehicle from disc and check wheels, doors, collision, and shared materials. Recover a two-way entrance from disc data or scripts and check original coordinates, area IDs, and landing points. Record missing or undecodable inputs. External reference data disqualifies an image-only result.
