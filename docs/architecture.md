# SALF.STORIES architecture and source guide

The development build targets 32-bit GTA San Andreas 1.0 US and SALF 1.0.0. One runtime supports the US PS2 releases of Vice City Stories (SLUS-21590) and Liberty City Stories (SLUS-21423). The [LCS installer](lcs-conversion.md) and [strict startup](stories.md) run from the start menu. VCS uses MPACK4 and its own save adapter. LCS uses an MPACK5 bootstrap. Both titles enter through CLoadingScreen::Begin and initialise the same CWorld, with its resource root set before any manager reads title data. Run the game only in the [standalone sandbox](host.md).

## Development environment

Run commands in PowerShell from `D:\dev\salf_ext`. The launcher checks this path. The default Ninja target compiles the plugins and the offline SCM tool. Preparing the sandbox also requires local game files, reference data, and external converters.

| Input | Configured location or requirement |
|---|---|
| Ninja and Python | Ninja 1.10 or later and Python 3 on PATH. Asset conversion also uses NumPy, Pillow, and FFmpeg. |
| LLVM-MinGW | Set `bin` in [build.ninja](../build.ninja) to the directory containing the i686 Clang drivers. The development machine uses `D:\Game\vcs_recomp\build\build-tools\llvm-mingw-20261020-ucrt-x86_64\bin`. |
| Dear ImGui | `gui` points to `D:\dev\roadwars_godot\platform\godot\third_party\imgui`. Keep the license path in [tasks.py](../tools/Build/tasks.py) in sync when changing it. |
| Console | [imgui-console](../vendor/imgui-console) is based on upstream commit `7840945b5a20ea9f4e83f98d1ad3d9379aede3ed` and retains its MIT license. |
| SA and SALF | `D:\Game\gtasa_clean` supplies the base installation. |
| VCS disc | The development tools read `D:\ps2_game\Grand Theft Auto - Vice City Stories (USA).iso`. The [in-game installer](pc-assets.md) reads the same filename from `update\gtavcs\` under the active game root. |
| LCS disc | The ASI reads `update\gtalcs\Grand Theft Auto - Liberty City Stories (USA).iso`. The offline script fixture can read the developer archive at `D:\ps2_game\Grand Theft Auto - Liberty City Stories (USA) (1).zip`. |
| LCS references | `D:\dev\g3DTZ\source` documents the PS2 structures. `D:\dev\reLCS-PS3\src\control` provides script semantics. Confirm the layout and opcode numbers against SLUS-21423. |
| Command definitions | [media.py](../tools/Assets/media.py) follows Sanny Builder's `vcs_ps2` and `lcs` modes under `D:\gta_tools\sanny_builder\data`, including `vcs_psp\VCSSCM.INI` and `lcs\LCSSCM.INI`. The LCS catalog supplies names and counts. Each supported layout requires an explicit binding. |
| Conversion dependencies | `D:\dev\MTA-VCS\tools`, `D:\dev\mta_map_tools`, and local SA skeleton references. See [player assets](player.md) and [cutscene data](cutscenes.md). |

## Build targets

The root Ninja file compiles each translation unit separately. Clang dependency files track incremental changes and response files carry linker arguments.

| Command | Output or check |
|---|---|
| `ninja` or `ninja all` | Both ASI plugins, the Mod Loader plugin, and the SCM tool |
| `ninja stories` | `build/SALF.STORIES.asi` and `build/VCSDisplay.asi` |
| `ninja modloader` | `build/vcs.modloader.dll` |
| `ninja scm` | `build/scm.exe` |
| `ninja headers` | Compile each registered header independently for syntax checking |
| `ninja test` | Script, save, installation, and Python tests using local fixtures |
| `ninja test-stories` | Compare full and segmented images for both releases, then test strict stops and opcode collisions. Requires the VCS pack and LCS script cache. |
| `ninja install-lcs` and `ninja verify-lcs` | Run the native sandbox installer offline or verify the installed LCS inventory without converting. |
| `ninja verify-ifp` | Rebuild animations in a temporary directory and compare them with the sandbox |
| `ninja install` | Check the sandbox and deploy plugins and licenses |
| `.\run.ps1 -Build -Test -NoLaunch` | Build, deploy, and test without launching the game |
| `ninja -t compdb cxx cc` | Print a compilation database for editors |
| `ninja progress` | Refresh the [progress tracker](progress.md) |

Add each new `.cpp` to the relevant compilation and link targets and each new `.h` to `headers`. Follow `.clang-format`. The engine interfaces depend on 32-bit pointers and the specified executable versions.

## Source map

Write all project documentation in English, including generated reports. Keep the root README focused on the overview and build instructions. Put detailed technical and testing guides in `docs/`.

The layout follows the local `D:\dev\VCSPC\VCS PC` reference. Use `C` for classes, `t` for records, `e` for enums, PascalCase for methods, `m_` for instance members, and `ms_` for static class state. Preserve external callbacks, disk layouts, and script log conventions.

| Previous location or feature | Entry points | Responsibilities |
|---|---|---|
| plugin/main.cpp | [Main.cpp](../src/Main.cpp), [Game.cpp](../src/Core/Game.cpp) | Host entry points. CGame manages scripts, the world, and debug state for one session. |
| Game identity | [Story.h](../src/Core/Story.h), [Game/VCS](../src/Game/VCS), [Game/LCS](../src/Game/LCS) | Each game owns its release profile, source opcode enum and format bindings. |
| Shared dispatch | [ScriptFormat.cpp](../src/Scripts/ScriptFormat.cpp), [CommandsShared.cpp](../src/Scripts/CommandsShared.cpp) | Resolve source commands before reading operands. Route verified operations to one implementation across games. |
| LCS installation | [LcsInstaller.cpp](../src/Installer/LcsInstaller.cpp), [lcs_package.py](../tools/Installer/lcs_package.py) | The ASI reads the disc, runs the packaged converter, decodes PCM banks and publishes verified files. Subsequent starts share the VCS directory watch and installation stamp checks. |
| SA player rules | [PlayerRules.cpp](../src/Platform/SA/PlayerRules.cpp) | After the SA MPACK bootstrap terminates, suppress scheduled native SCM threads and CJ's hunger, training and stat UI for both Stories games. Preserve the individual SA opcode bridge, health, stamina use, breath, NPC skill settings and original title callbacks. |
| Story startup | [CGame](../src/Core/Game.cpp), [CWorld](../src/World/World.cpp) | SALF activates MPACK4 or MPACK5 after verification. Both titles create one world and run the original resident script through the same scheduler. [ScriptDiagnostic.cpp](../src/Frontend/ScriptDiagnostic.cpp) owns the isolated frontend test. |
| World services | [PathFind.cpp](../src/World/PathFind.cpp), [TheZones.cpp](../src/World/TheZones.cpp), [Building.cpp](../src/World/Building.cpp) | Import each title's path tables into a common graph. Apply zone, road and visibility commands against world state. Indexed LCS overlays use the same building pool as other placements. |
| Cinematic scenes | [CutsceneManager.cpp](../src/Cutscenes/CutsceneManager.cpp), [CutsceneData.cpp](../src/Cutscenes/CutsceneData.cpp), [Clump.cpp](../src/Platform/SA/Clump.cpp) | Share the scene clock, camera, subtitles and voice lifecycle. Bind native tracks to named frames and skin tags, or use the VCS animation blocks and original facial tracks. The SA adapter owns RenderWare lifetime. |
| Model references and streaming | [ScriptImage.cpp](../src/Scripts/ScriptImage.cpp), [ModelInfo.cpp](../src/Streaming/ModelInfo.cpp), [ModelStore.cpp](../src/Streaming/ModelStore.cpp) | The shared script image resolves negative operands through the SCM name table. VCS binds those names to SA IDs. The LCS store maps names to disc slots and reads DFF and TXD members by slot. |
| plugin/host.cpp | [Host.cpp](../src/Platform/SA/Host.cpp), [CdStream.cpp](../src/Platform/SA/CdStream.cpp), [DLCManager.cpp](../src/Platform/SALF/DLCManager.cpp) | Version checks, a private streaming queue, and DLC paths. |
| scm/vm.hpp, runner.hpp | [ScriptImage.cpp](../src/Scripts/ScriptImage.cpp), [Script.cpp](../src/Scripts/Script.cpp) | CScriptImage reads the mission table, CScriptVM decodes instructions, CRunningScript stores thread state, and CTheScripts schedules execution. |
| bridge/stage.hpp, mission_ops.inl, world.inl | [ScriptCommands.cpp](../src/Scripts/ScriptCommands.cpp), [World.h](../src/World/World.h) | CWorld coordinates characters, vehicles, objects, weather, cameras, entrances, and cutscenes. Commands*.cpp files group handlers by function. |
| bridge/cinema.hpp, face.hpp | [CutsceneManager.cpp](../src/Cutscenes/CutsceneManager.cpp), [FacialAnimation.cpp](../src/Animation/FacialAnimation.cpp) | CCutsceneMgr synchronizes scenes and cameras. CFacialAnimation deforms the face mesh. |
| bridge/radio.hpp, climate.hpp | [RadioTrackManager.cpp](../src/Audio/RadioTrackManager.cpp), [Audio.cpp](../src/Audio/Audio.cpp), [Weather.cpp](../src/Renderer/Weather.cpp) | [SA radio integration](radio.md), dialogue, and CTimeCycle weather sampling. |
| VCS world rendering | [CustomBuildingRenderer.cpp](../src/Renderer/CustomBuildingRenderer.cpp), [CarFXRenderer.cpp](../src/Renderer/CarFXRenderer.cpp), [shaders](../src/Shader) | [Buildings, vehicles, water, player lighting and map coronas](world-rendering.md) |
| VCS post effects | [PostEffects.cpp](../src/Renderer/PostEffects.cpp), [PostEffects.hlsl](../src/Shader/PostEffects.hlsl) | [GS radiosity, colour, trails and GPU tests](post-effects.md) |
| plugin/setup.hpp, slot_pages.inl | [Frontend.cpp](../src/Frontend/Frontend.cpp), [SavePages.cpp](../src/Frontend/SavePages.cpp), [LoadingScreen.cpp](../src/Frontend/LoadingScreen.cpp) | Menus, CMenuManager save pages, and installation progress. SALF draws the slots. |
| save.hpp, plugin/save_game.inl | [PcSave.cpp](../src/SaveGame/PcSave.cpp), [GenericGameStorage.cpp](../src/SaveGame/GenericGameStorage.cpp), [GameStorage.cpp](../src/SaveGame/GameStorage.cpp) | Save encoding, file transactions, and player restoration. |
| install/*.hpp | [Installer.cpp](../src/Installer/Installer.cpp), [IsoReader.cpp](../src/Installer/IsoReader.cpp), [Overrides.cpp](../src/Installer/Overrides.cpp) | CGameInstaller handles installation, verification, and recovery. CISOReader reads the disc. Overrides resolve separately. |
| plugin/live.hpp, console.hpp | [DebugMenu.cpp](../src/Debug/DebugMenu.cpp), [Console.cpp](../src/Debug/Console.cpp) | F10 and T share one imgui-console registry and completion logic. F10 also hosts the SCM Opcodes tab. [FrameCounter.cpp](../src/Debug/FrameCounter.cpp) draws coordinates, FPS, weather and interior ID. |
| Debug commands | [Trainer.cpp](../src/Debug/Trainer.cpp), [DebugVehicle.cpp](../src/Debug/DebugVehicle.cpp) | CDebugMenu registers the trainer once per session. The editors queue actions for the game thread. The trainer restores temporary flags before script execution and reapplies only the active overrides after the world update. Session teardown releases pending overrides. |
| plugin/*test.hpp, cli.cpp | [In-game tests](../tests/InGame), [offline tool](../tools/Build/Scm.cpp) | In-game drivers require test flags. Offline tests live in tests/Unit and tests/Integration. |

Python tools live in `tools/Assets`, `tools/Build`, `tools/Installer` and `tools/Validation`. Use `ninja stories`, `Start-Stories.cmd` and `Start-Stories-Debug.cmd`. Vendored code keeps its upstream layout.

See [Stories element bindings](elements.md) for source identities, extended model slots, handling profiles and outstanding verification.

## Script and engine boundaries

1. [VCS commands](../src/Game/VCS/ScriptCommands.h) and [LCS commands](../src/Game/LCS/ScriptCommands.h) retain US script IDs in `stories::vcs` and `stories::lcs`. The VM in `stories::scm` preserves byte offsets and reads segments from the original mission table. See [shared translation](stories.md#adding-a-command) before adding an opcode.
2. [SA commands](../src/Platform/SA/ScriptOpcodes.h) have a separate namespace and enum. [CScriptEngine](../src/Platform/SA/ScriptEngine.h) accepts only that enum. Check the SA operands and output variables before adding a handler to the appropriate command file.
3. [Addresses.h](../src/Platform/SA/Addresses.h) and [Offsets.h](../src/Platform/SALF/Offsets.h) centralize SA addresses and SALF save page offsets. Platform adapters validate individual call sites.
4. Scripts register vehicles, pedestrians, objects, markers, spheres, and fires under an owner. Restarting a mission allocates a new owner. Nested workers inherit the mission owner. Cleanup releases only that owner's handles. Mission numbers identify traces and tests and do not control handler availability.

## Traffic and population

[TrafficConverter](../src/Installer/TrafficConverter.cpp) resolves the original US resource image
during installation. [TrafficData](../src/World/TrafficData.cpp) loads the validated, pointer-free
`data/paths/traffic.dat` without opening an ISO. LCS uses [CPathFind](../src/World/PathFind.cpp)
to read the installed node lists, edges, pedestrian groups and native lane records from
`PATHS`. Each world owns its script closures and zone edits.
[CPathNetwork](../src/Platform/SA/PathNetwork.cpp) translates the graph into SA sectors.
[CTraffic](../src/Platform/SA/Traffic.cpp) mounts them in ThePaths and configures SA population
groups. SA handles ambient entities, steering and pedestrian tasks. See [Traffic validation](traffic.md) for the table layout, test modes
and outstanding differences from the PS2 simulation.

## VCS vehicle and weapon configuration

The US release stores compiled configuration in `PS2/GAME.DTZ`. The installer verifies
the disc member and places the runtime tables directly in `data`. Both Stories games
use the [same resource manifest and handling converter](resource-loading.md). The SA loader
reads its stock definitions alongside [the active title's independent slots](elements.md#remaining-stock-registrations).
The installer derives the VCS vehicle IDE from the converted roster, preserving TXD names,
chassis, animation groups and the initial handling donor. The roster exporter sets game text keys,
compatible traffic classes, frequencies and supported wheel scales from VCS. The two
additional VCS leisure boat classes use SA's leisure boat class. The installer can
migrate the exact previous base IDE with backup consent. Custom base IDEs are preserved.

| File | Fields in order |
| --- | --- |
| `vehicles.tsv` | Model ID, game text key, chassis, front/rear wheel scale, wheel ID, frequency, class |
| `handling.cfg` | SA vehicle name and 35 standard fields. Comments preserve PS2 IDs, speed limits and the VCS transmission table. |
| `vehaudio.dat` | Model ID, rev and idle sample IDs, PS2 engine bank, first PC sample, sample count, horn sample and frequency, siren sample and frequency |
| `weapon.dat` | Weapon ID, fire type, range, firing interval and reload in milliseconds, clip size, damage, model ID, slot |

The weapon lookup follows the second pointer used by SLUS-21590 at `0x407130`.
The adapter keeps range, clip and damage in the source records, leaving SA's
shared weapon profiles intact. Native gun tasks still use SA firing parameters.
Scripted drive-by bursts use the active gun's interval and reload time.
The SA task retains aiming, line-of-sight, firing, ammo and hit processing.

[SoundBank.cpp](../src/Installer/SoundBank.cpp) converts the PS2 SDT and RAW
pairs into `audio/sfx/VCS`. The first 292 samples retain their bank-zero IDs.
The other 77 come from banks 4 through 25, 30 and 35. The decoder stores the
original sample rate and converts ADPCM repeat flags to PCM loop points.
SLUS-21590 at `0x1B920C` selects idle sounds from `0x4A9538` by near bank.
The rev, horn and siren fields follow g3DTZ `CVehicleModelInfo` at `0x284`.

The ASI extracts the six signed gear offsets and the acceleration, release,
idle and free-rev rates into `.install/source/engine-v1.dat` from each verified
US executable. [PackageLocator.cpp](../src/Installer/PackageLocator.cpp)
also publishes this file for an existing managed package when its disc is
available. Packages without matching tuning retain the previous engine path.

[VehicleAudioEntity.cpp](../src/Audio/VehicleAudioEntity.cpp) advances the
driving state on a 30 Hz game clock. It uses changes in throttle, traction,
gear, speed and slope to mix idle, acceleration, cruise, lift and distant
engine samples. Traffic uses the distant set. Boats, JetSkis, aircraft, RC
vehicles and trains have separate layer choices. The response curves, shift
duration and distance envelopes are approximations. The source disc supplies
sample data and tuning but does not establish listening parity.

[VehicleAudio.cpp](../src/Platform/SA/VehicleAudio.cpp) intercepts engine
calls for bound Stories vehicles and chains other calls to the original
SA or SALF handler. It tracks each voice by vehicle handle, source, owner
and generation. It supplies the PS2 sample length and loop time to the
virtual channel manager. [GameAudio.cpp](../src/Platform/SA/GameAudio.cpp)
resolves the physical channel to its current voice before selecting PCM.
SA handles spatial attenuation, Doppler, sound priorities, radio, pause,
and secondary events such as doors, horns and sirens.

Use `ninja verify-vehicle-profiles` to compare disc profiles and replay
driving inputs at 30, 60 and 120 FPS. In the sandbox, compare `SFX drive`
phase changes with `SFX PS2` channel submissions in `host.log`. A successful
submission cannot establish speaker output or acoustic fidelity.
Use `ninja verify-installed-iso` for the VCS disc mapping. For the assisted
VCS motorcycle sweep, set `STORIES_DRIVE_TEST=1` in the test process and run
`.\run.ps1 -Build -Smoke -Probe`. The smoke driver seats the rider and the
probe applies throttle for 25 smoke ticks before releasing it. This is an
audio test and provides no mission completion evidence.

Compatible vehicles share a handling copy keyed by host model and Stories source.
[CBoat](../src/Entities/Boat.cpp) owns the native boat table, buoyancy and centre of mass for each
bound vessel. JETSKI is a boat subtype with additional rider input. Ordinary boats skip the
lean calculation. Specialized bike physics, SA suspension and model flags retain their host setup.
A car entering cruise through `0052` joins the VCS road graph along its current heading.
Junctions prefer the straightest available lane. The script can replace or stop that route.

Run `ninja verify-iso-core` to compare the native tables against the original disc and
exercise cancellation, repair and offline reuse. The in-game
campaign test's `status` command prints physical mass, turn mass, gear count and acceleration.
A probe logs actual clip decreases as `DRIVEBY shot` entries.

## First installation of PS2 vehicle assets

The [native installer](../src/Installer/VehicleConverter.cpp) reads the US `PS2/GAME.DTZ`
directory. It keeps all 111 vehicle IDs, chassis types and automobile attachment
positions in `.install/source/vehicles.bin`. The [model archive converter](../src/Installer/ModelArchive.cpp)
uses streamed disc assets and resident data to build `models/gta3.img` and
`models/gta3.dir`. It records 111 converted vehicles, 161 pedestrians, 38 weapons
and two exclusions in `.install/roster.tsv`. Missing index files are regenerated
from the ISO. The legacy attachment repair path is restricted to isolated tests.

The [disc worker](../tools/Installer/install_disc.py) builds the map and scene
archives in the installation workspace. [Model bindings](../tools/Installer/models.py)
retain the SA vehicle and weapon lookup names while selecting the converted PS2
DFF and TXD entries. The host IMG indices exclude replaced models. The worker
uses the player mesh from the current conversion to resolve scene skeletons.

See [Disc conversion and verification](iso-conversion.md) for the player path, sandbox
commands and remaining dependencies. `ninja verify-first-install` checks the complete
isolated runtime package. `ninja verify-legacy-roster` exercises the old development
fixture separately.

## Animation coverage

Use `ninja verify-ifp` or `python -B -m tools.Validation.check_ifp --iso "path-to-us.iso"`. The verifier reads the installed sandbox and writes temporary files under `build`. Player overrides can produce differences.

| Asset | Conversion and playback | Recorded coverage |
|---|---|---|
| `anim/ped.ifp` | [roster.py](../tools/Assets/roster.py) exports ANP3 and replaces matching names. DLCManager redirects animation reads while VCS is active. | All 294 SA slots keep their order. 24 match fresh PS2 conversions. The remaining 270 retain SA data, including vehicle entry, exit, and weapon actions. |
| `models/baxter.img` â†’ `vcposes.ifp` | [cast.py](../tools/Assets/cast.py) extracts mission poses with group, ID, and flags. [CommandsAudio.cpp](../src/Scripts/CommandsAudio.cpp) checks the block and calls SA's `BlendAnimation`. | All 12 bindings were checked. `jaw_test` uses only jaw tag 8. |
| `models/baxter.img` â†’ `vcoffice.ifp` | [sandbox.py](../tools/Build/sandbox.py) selects tracks for JERA1 from the cast cache and DFF skeletons. CCutsceneMgr synchronizes SA playback to audio. | Three 32-bone sets cover `csplr`, `csjerry`, and `cs_swivchair`. Scene transforms and FAC1 facial weights load separately. |
| `anim/cuts.img` | [CutsceneData.cpp](../src/Cutscenes/CutsceneData.cpp) checks camera samples, subtitles, and clip names. | JERA1 has seven objects, 8,413 camera samples, and 34 subtitle cues. Only a subset of objects uses skeletal animation. |

Of 28 converted movement clips, `jog_maleb`, `skate_skate_idle`, `skate_skate_run`, and `skate_skate_sprint` have no matching SA slot. File checks alone cannot establish pose, speech, or gameplay fidelity.

## Historical audit, 27 December 2026

These results describe the initial Ninja migration. Use fresh logs to assess a later build.

- The migration replaced implementation fragments in `.hpp` and `.inl` files with independent translation units. Tests, tools, and the game share the VM. The original snapshot was stored under `build/before-ninja-20261227-203356`.
- The split exposed array decay in the save path length calculation. CFileMgr now retains the array length. The file signature and persistent variable order stayed unchanged. Save and cancel checks used `build/save-regression` without touching player slots.
- SA crashed once while extracting animation speed during airport dialogue. Fading loops now retain a base animation through [CAnimBlendAssociation](../src/Animation/AnimBlendAssociation.h). Two later assisted runs passed that point and completed the mission. Intermittent faults remain possible.
- The test skipped the opening and assisted travel. The original script evaluated the objectives and reward. `build/mission-test/report.json` recorded the $50 JER_A01 award and ARMYH ground heights. Cancelling a save after reloading preserved its SHA-256 digest.
- `build/mission-test/unbound.tsv` recorded 21 incomplete opcode types within the mission segment. Including shared routines yielded 65 types across 598 sites. Examples included movement group setter `015F` and query `042B`. Switching groups also requires working runtime handlers.
- Across threads, the audit counted 52 VM, 181 HOST, and 142 MISSING opcode types. Different inputs can place a command in multiple categories. Some host handlers approximate the original behavior. Missing handlers, unknown signatures, and execution faults remain distinct.
- `build/console-test/result.json` covered F10, both tabs, 12 command submissions, freeze and live updates, filtering, and export. The private CdStream queue passed without interacting with other game processes.
- `build/ninja-office.log` covered the office from second 36 to sample 8,412. SA reported three active clips and 6,251 facial updates each for Victor and Jerry. No frame-by-frame PS2 comparison was performed.
- `build/ninja-final.log` covered 45 Python tests, C++ unit tests, and 101 installed script segments. All 2,233 original game files matched the baseline. Five of six user files matched. The pre-existing difference in `gta_sa.set` was preserved.
