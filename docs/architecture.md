# SALF VCS architecture and source guide

The development build targets 32-bit GTA San Andreas 1.0 US, SALF 1.0.0, and the US PS2 release of Vice City Stories (SLUS-21590). Run the game only in the [standalone sandbox](host.md).

## Development environment

Run commands in PowerShell from `D:\dev\salf_ext`. The launcher checks this path. The default Ninja target compiles the plugins and the offline SCM tool. Preparing the sandbox also requires local game files, reference data, and external converters.

| Input | Configured location or requirement |
|---|---|
| Ninja and Python | Ninja 1.10 or later and Python 3 on PATH. Asset conversion also uses NumPy, Pillow, and FFmpeg. |
| LLVM-MinGW | Set `bin` in [build.ninja](../build.ninja) to the directory containing the i686 Clang drivers. The development machine uses `D:\Game\vcs_recomp\build\build-tools\llvm-mingw-20261020-ucrt-x86_64\bin`. |
| Dear ImGui | `gui` points to `D:\dev\roadwars_godot\platform\godot\third_party\imgui`. Keep the license path in [tasks.py](../tools/Build/tasks.py) in sync when changing it. |
| Console | [imgui-console](../vendor/imgui-console) is based on upstream commit `7840945b5a20ea9f4e83f98d1ad3d9379aede3ed` and retains its MIT license. |
| SA and SALF | `D:\Game\gtasa_clean` supplies the base installation. |
| VCS disc | The development tools read `D:\ps2_game\Grand Theft Auto - Vice City Stories (USA).iso`. The [in-game installer](pc-assets.md) uses a separate input path. |
| Command definitions | Sanny Builder's `D:\gta_tools\sanny_builder\data\vcs_psp\VCSSCM.INI` and the `vcs_ps2` mode supply decoding data and command names. |
| Conversion dependencies | `D:\dev\MTA-VCS\tools`, `D:\dev\mta_map_tools`, and local SA skeleton references. See [player assets](player.md) and [cutscene data](cutscenes.md). |

## Build targets

The root Ninja file compiles each translation unit separately. Clang dependency files track incremental changes and response files carry linker arguments.

| Command | Output or check |
|---|---|
| `ninja` or `ninja all` | Both ASI plugins, the Mod Loader plugin, and the SCM tool |
| `ninja vcs` | `build/SALF.VCS.asi` and `build/VCSDisplay.asi` |
| `ninja modloader` | `build/vcs.modloader.dll` |
| `ninja scm` | `build/scm.exe` |
| `ninja headers` | Compile each registered header independently for syntax checking |
| `ninja test` | Script, save, installation, and Python tests using local fixtures |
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
| plugin/host.cpp | [Host.cpp](../src/Platform/SA/Host.cpp), [CdStream.cpp](../src/Platform/SA/CdStream.cpp), [DLCManager.cpp](../src/Platform/SALF/DLCManager.cpp) | Version checks, a private streaming queue, and DLC paths. |
| scm/vm.hpp, runner.hpp | [ScriptImage.cpp](../src/Scripts/ScriptImage.cpp), [Script.cpp](../src/Scripts/Script.cpp) | CScriptImage reads the mission table, CScriptVM decodes instructions, CRunningScript stores thread state, and CTheScripts schedules execution. |
| bridge/stage.hpp, mission_ops.inl, world.inl | [ScriptCommands.cpp](../src/Scripts/ScriptCommands.cpp), [World.h](../src/World/World.h) | CWorld coordinates characters, vehicles, objects, weather, cameras, entrances, and cutscenes. Commands*.cpp files group handlers by function. |
| bridge/cinema.hpp, face.hpp | [CutsceneManager.cpp](../src/Cutscenes/CutsceneManager.cpp), [FacialAnimation.cpp](../src/Animation/FacialAnimation.cpp) | CCutsceneMgr synchronizes scenes and cameras. CFacialAnimation deforms the face mesh. |
| bridge/radio.hpp, climate.hpp | [Audio.cpp](../src/Audio/Audio.cpp), [Weather.cpp](../src/Renderer/Weather.cpp) | Radio, dialogue, and CTimeCycle weather sampling. |
| VCS world rendering | [CustomBuildingRenderer.cpp](../src/Renderer/CustomBuildingRenderer.cpp), [CarFXRenderer.cpp](../src/Renderer/CarFXRenderer.cpp), [shaders](../src/Shader) | [Buildings, vehicles, water, player lighting and map coronas](world-rendering.md) |
| VCS post effects | [PostEffects.cpp](../src/Renderer/PostEffects.cpp), [PostEffects.hlsl](../src/Shader/PostEffects.hlsl) | [GS radiosity, colour, trails and GPU tests](post-effects.md) |
| plugin/setup.hpp, slot_pages.inl | [Frontend.cpp](../src/Frontend/Frontend.cpp), [SavePages.cpp](../src/Frontend/SavePages.cpp), [LoadingScreen.cpp](../src/Frontend/LoadingScreen.cpp) | Menus, CMenuManager save pages, and installation progress. SALF draws the slots. |
| save.hpp, plugin/save_game.inl | [PcSave.cpp](../src/SaveGame/PcSave.cpp), [GenericGameStorage.cpp](../src/SaveGame/GenericGameStorage.cpp), [GameStorage.cpp](../src/SaveGame/GameStorage.cpp) | Save encoding, file transactions, and player restoration. |
| install/*.hpp | [Installer.cpp](../src/Installer/Installer.cpp), [IsoReader.cpp](../src/Installer/IsoReader.cpp), [Overrides.cpp](../src/Installer/Overrides.cpp) | CGameInstaller handles installation, verification, and recovery. CISOReader reads the disc. Overrides resolve separately. |
| plugin/live.hpp, console.hpp | [DebugMenu.cpp](../src/Debug/DebugMenu.cpp), [Console.h](../src/Debug/Console.h) | The F10 Console and SCM Opcodes tabs use imgui-console. |
| plugin/*test.hpp, cli.cpp | [In-game tests](../tests/InGame), [offline tool](../tools/Build/Scm.cpp) | In-game drivers require test flags. Offline tests live in tests/Unit and tests/Integration. |

The initial split reorganized 37 source files into 51 implementation files and 50 headers. Python tools live in `tools/Assets`, `tools/Build`, and `tools/Validation`. Legacy entry points remain available. Vendored code keeps its upstream layout.

## Script and engine boundaries

1. [VCS commands](../src/Scripts/ScriptCommands.h) retain US script IDs. Signature decoding and operand reads are separate from dispatch. The VM preserves byte offsets and reads segments from the original mission table.
2. [SA commands](../src/Platform/SA/ScriptOpcodes.h) have a separate namespace and enum. [CScriptEngine](../src/Platform/SA/ScriptEngine.h) accepts only that enum. Check the SA operands and output variables before adding a handler to the appropriate command file.
3. [Addresses.h](../src/Platform/SA/Addresses.h) and [Offsets.h](../src/Platform/SALF/Offsets.h) centralize SA addresses and SALF save page offsets. Platform adapters validate individual call sites.
4. Scripts register vehicles, pedestrians, objects, markers, spheres, and fires under an owner. Restarting a mission allocates a new owner. Nested workers inherit the mission owner. Cleanup releases only that owner's handles. Mission numbers identify traces and tests and do not control handler availability.

## First installation of PS2 vehicle assets

The menu's [native installer](../src/Installer/VehicleConverter.cpp) reads the US `PS2/GAME.DTZ`
model directory and retains the 111 vehicle IDs, chassis types and automobile attachment positions
in `.install/source/vehicles.bin`. It checks the base roster before applying mods, matches
`models.tsv` to `vehicles.ide` and checks both IMG directories. Missing car frames are appended
without renumbering existing frames. Replacing an older archive requires the existing backup confirmation.

The [development converter](../tools/Assets/roster.py) still produces the base mesh, texture,
collision and animation pack. It uses the PS2 streams, shared wheels, local compatibility models and
SA definitions. The native core alone cannot generate this entire pack from an empty directory.
The 109 mapped vehicles include 24 compatibility bodies. Two flight models remain unbound.

Run `ninja verify-first-install` to test an isolated copy of the US disc, cancellation, resume,
an empty model cache, the native seat check, repair of stripped frames and reuse without the ISO.
The test requires the development converter and local model inputs. Temporary assets are removed
afterwards. The report is `build/vehicle-audit/first-install.csv`. Use `ninja verify-vehicles`
to check the installed sandbox separately. Neither command tests player input.

## Animation coverage

Use `ninja verify-ifp` or `python -B -m tools.Validation.check_ifp --iso "path-to-us.iso"`. The verifier reads the installed sandbox and writes temporary files under `build`. Player overrides can produce differences.

| Asset | Conversion and playback | Recorded coverage |
|---|---|---|
| `anim/ped.ifp` | [roster.py](../tools/Assets/roster.py) exports ANP3 and replaces matching names. DLCManager redirects animation reads while VCS is active. | All 294 SA slots keep their order. 24 match fresh PS2 conversions. The remaining 270 retain SA data, including vehicle entry, exit, and weapon actions. |
| `models/baxter.img` → `vcposes.ifp` | [cast.py](../tools/Assets/cast.py) extracts mission poses with group, ID, and flags. [CommandsAudio.cpp](../src/Scripts/CommandsAudio.cpp) checks the block and calls SA's `BlendAnimation`. | All 12 bindings were checked. `jaw_test` uses only jaw tag 8. |
| `models/baxter.img` → `vcoffice.ifp` | [sandbox.py](../tools/Build/sandbox.py) selects tracks for JERA1 from the cast cache and DFF skeletons. CCutsceneMgr synchronizes SA playback to audio. | Three 32-bone sets cover `csplr`, `csjerry`, and `cs_swivchair`. Scene transforms and FAC1 facial weights load separately. |
| `anim/cuts.img` | [CutsceneData.cpp](../src/Cutscenes/CutsceneData.cpp) checks camera samples, subtitles, and clip names. | JERA1 has seven objects, 8,413 camera samples, and 34 subtitle cues. Only a subset of objects uses skeletal animation. |

Of 28 converted movement clips, `jog_maleb`, `skate_skate_idle`, `skate_skate_run`, and `skate_skate_sprint` have no matching SA slot and remain in the development cache. Some models and animations still require development tools. File checks alone cannot establish pose, speech, or gameplay fidelity.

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
