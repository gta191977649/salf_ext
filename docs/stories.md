# San Andreas Stories Runtime script verification

Select the title from SALF's New Game menu. VCS uses MPACK4. [LCS installation](lcs-conversion.md) uses the shared installation check before opening MPACK5. The launcher's diagnostic flags select the isolated frontend checks.

## Runtime layout

| Owner | Responsibility |
|---|---|
| [Core](../src/Core/Story.h) | `eStory` selects an immutable `tStoryProfile`. Each session owns its script image, VM and log. |
| [Game/VCS](../src/Game/VCS) and [Game/LCS](../src/Game/LCS) | Define the release hashes, mission table dimensions, script IDs, operand forms and mappings to `scm::eOperation`. |
| [Scripts](../src/Scripts) | Read the original image or verified segments, decode instructions, schedule threads, apply VM operations and dispatch common host commands. The source ID stays available for trace, disassembly and release-specific severity policy. VM and world switches use semantic operations. |
| [Streaming](../src/Streaming) | Bind names to resource IDs and read archive members. Only the script image interprets the SCM model table and its negative operands. |
| [Platform/SA](../src/Platform/SA) | Translate to SA's command enum, call the engine and collect outputs. Native addresses stay here. |
| [Frontend](../src/Frontend/Frontend.cpp) | Find free SALF rows, serialize preparation and join the worker. Activate the selected mission pack on the game thread after verification. |

Both games use `SASR.asi`. Each game has its own [graphics profile](post-effects.md) in `scripts\SASR.ini`. [Resource discovery](resource-loading.md) identifies each game by its own `data/gta.dat`. VCS retains its save tag and pack ID. The menu diagnostic creates no world, player or save. The [story test](lcs-conversion.md#verification) mounts the converted world and lets the original script request a player.

## Preparing scripts

The menu uses the original script from `update/gtalcs/data` and reads verified segments on demand. The isolated `-LcsTest` driver prefers the installed full image. It can also use a separate developer fixture. The [offline fixture builder](../tools/Installer/lcs.py) opens the [configured archive](architecture.md#development-environment) read-only and checks the ISO entry, boot identity, executable digest and original SCM hash.

The cache at `build/disc/lcs` contains `main.scm` (1,345,827 bytes), `script/missions.sha256` and `manifest.json`. To generate or repair this cache independently, run the following commands from the project root.

```powershell
python -B -m tools.Installer.lcs
ninja scm
.\build\scm.exe --title lcs verify
.\build\scm.exe --title lcs catalog
```

With the existing VCS pack installed, run `ninja test-stories`. It compares all 101 VCS and 118 LCS original segments with their on-demand reads. These are segment counts. The tests also cover invalid layouts, source ID collisions, negation, output validation, fixed-width names and strict stops. The offline VM has no SA services. Its first LCS host request stops at `0431`.

## Session changes and debug output

The [pause menu](test-build.md#switching-between-stories-games) stages the target package before confirmation.
Cross-title starts request a full SALF world reload. The final camera restart creates a new session once
the target bootstrap has run. The existing VCS script-only restart is available for an unchanged VCS world.

[DebugMenu.cpp](../src/Debug/DebugMenu.cpp) uses the active script image for names and semantic operations
for creation events. A returned handle of -1 produces a warning. Commands without a handle produce no creation
confirmation. The FPS counter belongs to the presentation callback and keeps its setting across games.
Radio and weather controls are available only when the VCS services are active.

## Checking the sandbox

Run each session separately with the other sandbox closed. The launcher prints its PID. Background tests use a private desktop and leave the process running for inspection. Close only the test instance you launched after checking its PID and executable path.

```powershell
.\run.ps1 -Build -LcsTest -BackgroundTest
# Wait for LCS TEST complete in build/sandbox/host.log and close that test.
.\run.ps1 -MenuTest -Strict -VerifyCommands -BackgroundTest
# After the VCS readback, check the logs using the PID from the LCS run.
$lcsProcessId = Read-Host 'LCS test PID'
python -B -m tools.Validation.check_stories --lcs-pid $lcsProcessId --vcs-log build/runtime.log
```

The VCS run requires an installed VCS pack. Omit the second launch and `--vcs-log` for an LCS-only check. The LCS launcher rejects `-Prepare` and VCS gameplay modes. To verify the installer and the mounted story test on the same build, also run `-LcsInstallTest` and `-LcsStoryTest -Probe` separately. Pass their PIDs as `--install-pid` and `--story-pid` to the validation command above. The story check covers the two splash draws and native player initialization. Frontend diagnostics stay in `build/reports/lcs/<pid>-<tick>.log`. The [LCS progress workbook](progress.md#lcs-progress) uses `build/lcs-runtime.log` and archived gameplay sessions. Run `ninja progress` to refresh both titles.

* **LCS frontend diagnostic** follows the original jumps and `SCRIPT_NAME`. The stats commands `0431` and `0312` must write 111 and 171 to SA. The original script sets the wanted limit to four and starts a fade. Its retail and multiplayer queries use the release profile and session mode. It initializes variables, registers six taxi pickup points and launches `INITOB`. The first missing operation is `02A0 CREATE_OBJECT_NO_OFFSET` at `0x42950`. The instruction pointer remains there and no object handle is written. The frontend restores the temporary engine state.
* **LCS isolated checks** run only under `-LcsTest`. A separate VM reads original commands for fading, normal and inverted predicates, both branch outcomes and the two clock outputs. The frontend clock may be zero. These checks leave the stopped startup thread untouched. The driver also cancels once, reopens twice, toggles the opcode view and checks the menu state after exit.
* **VCS strict startup** records the original `00C9` fade and checks `005A` against SA's clock in an isolated call under `-VerifyCommands`. Mission completion requires separate strict gameplay evidence.

## Adding a command

1. Check the source release, original instruction boundaries, argument tags, outputs and branch targets. Inspect both catalogs with `scm.exe --title vcs catalog` and `scm.exe --title lcs catalog`. For example, LCS `00BF` shares clock semantics with VCS `005A`. Identical numeric IDs can have different meanings.
2. Bind the native enum in the game's `ScriptFormat.cpp`. Use `Unknown` for unverified layouts and `Missing` for decoded commands without semantics. Sanny Builder metadata alone cannot authorize execution. Use a common operation for equivalent argument conventions and side effects. Give unlike contracts distinct operations, including player indices and ped handles.
3. Implement verified behavior once in the VM or [shared handlers](../src/Scripts/CommandsShared.cpp). Keep game-specific behavior local. Permit a handler in [frontend startup](../src/Frontend/ScriptDiagnostic.cpp) only when its required services and state restoration have been verified.
4. Add original-script and failure-path tests. Update [the log checker](../tools/Validation/check_stories.py) with the new observed boundary when support advances. Never skip an instruction to reach a later test.
