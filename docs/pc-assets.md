# VCS installation and PC assets

The development build loads VCS from `D:\dev\salf_ext\build\sandbox\update\gtavcs`. The local VC installation at `D:\Game\gtasa_clean\update\gtavc` and the 20th Anniversary edition served as layout and archive references. VCS reads its own weather, mission, and cutscene files.

## Installation

Prepare the [development sandbox](architecture.md#development-environment) first. The native installer handles core archives. A fresh sandbox still needs the development converters for the map, characters, vehicles, skeletons, and facial data.

For in-game installation or repair, place the US PS2 image (SLUS-21590) at `build\sandbox\update\gtavcs\gtavcs.iso`. Select **Vice City Stories** in SALF. The ASI checks the disc, converts core archives, and displays progress. Confirm the new game when prompted. After a successful installation you can remove the image until a repair requires it. Cancelling preserves staged files for validation on the next attempt. Repair asks for confirmation and backs up existing resources before replacing them.

| Relative path | Contents |
|---|---|
| `data/gta_vcs.dat`, `data/default.dat`, `data/maps` | Load lists, models, placements, interiors, and entrances |
| `data/main.scm`, `data/script/missions.sha256` | Original script and checksums for 101 segments loaded through the original mission table |
| `data/timecyc.dat`, `data/weather.dat` | VCS colors, weather sequence, and wind |
| `models/gta3.img`, `models/gta3.dir` | Characters, vehicles, weapons, and textures. The IMG has an SA VER2 index. The DIR supports tools that read VC sectors. |
| `models/city.img`, `models/baxter.img`, `models/radar.img` | City, base, and cutscene models plus 144 radar tiles |
| `anim/ped.ifp`, `anim/cuts.dir`, `anim/cuts.img` | SA-compatible animations and VC-style archives for 49 CUT, DAT, and IFP sets including INTRO |
| `audio/JERA1.wav`, `audio/*.wav`, `audio/streams` | Opening dialogue, 32 first-mission voice clips, and nine station streams |
| `text/american.gxt` | Original text, subtitles, and radio station names |
| `txd`, `movies` | Reserved for frontend textures and video |
| `.install`, `.mods` | Original color data, staged files, host indices, skeleton caches, and rebuildable mod archives |

Put overrides in the sandbox's Mod Loader directory, for example `modloader/MyWeather/gtavcs/data/timecyc.dat`. Reload VCS and enter `source timecyc.dat` in F10 to inspect the active file. Keep the base archives intact.

## Model coverage

The development roster in `build/roster/roster.json` records sources, mappings, and gaps. The reference export mapped 159 character models, 109 vehicles, and 38 weapon models. It converted 85 vehicle bodies directly from the disc, including the Barracks truck. The other 24 used local compatibility models. SA supplies chassis behavior, driving and weapon animations, and vehicle names. The convoy uses scripted positions and speeds, with approximations for turns and camera interpolation.

IDs 15 and 369 lack separate model streams. Records 143 and 365 need conversion support. Aircraft 279 and 280 need bindings. Weapons mapped to a different class of SA slot require individual behavior checks. See [animation coverage](architecture.md#animation-coverage) for the movement library.

## Weather

The converter copies the 12,288-byte timecycle table from `PS2/GAME.DTZ` unchanged to `.install/source/timecyc.bin`. It emits 192 rows of 56 fields grouped by weather, retaining signed fog distances. `weather.dat` contains 256 consecutive little-endian 16-bit weather IDs and eight single-precision wind coefficients from the US executable.

| VCS ID | Weather |
|---|---|
| 0 | Sunny |
| 1 | Cloudy |
| 2 | Rain |
| 3 | Fog |
| 4 | Extra sunny |
| 5 | Hurricane |
| 6 | Special scene palette |
| 7 | Ultra sunny |

The VM handles forced, immediate, released, saved, and restored weather as well as extra palettes. Each frame it interpolates between hours and weather states using the game clock. SA receives sky, lighting, shadows, clouds, water, fog, and draw distances. SA renders rain, particles, and post effects, so the image may differ from PS2 output.

## Verification and limitations

- `.\run.ps1 -Test -NoLaunch` checks the installed files. Offline checks still require the development image and conversion cache. Ordinary play uses installed assets.
- `.\run.ps1 -MenuTest -WeatherTest` plays the opening and checks eight weather IDs at two times of day. Run `python -B tools/check_weather.py` to inspect colors and draw distances in `build/runtime.log`. Captures go to `build/sandbox/probe`.
- `.\run.ps1 -MenuTest -MissionTest` skips the opening and assists travel. The original SCM evaluates success. Run `python -B tools/check_mission.py` to check completion and barracks transitions.
- Archive conversion alone does not verify playback. See the [opening scene checks](cutscenes.md). SA supplies vehicle physics. Full mission coverage and all title transitions remain unverified.
- If native D3D9 initialization fails on the test machine, the sandbox can use 32-bit DXVK 2.6.1 from the local `gtasa_carcer_city` installation. For that version only, `Start-VCS.cmd` and `run.ps1` exclude the conflicting Bandicam Vulkan layer in the sandbox process. Other recording settings remain unchanged.
