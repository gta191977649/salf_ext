# SALF.STORIES script verification

From a fresh SALF New Game menu in the standalone sandbox, select **Grand Theft Auto: Liberty City Stories** for [installation and strict startup](lcs-conversion.md). The screen reports the first unsupported command. F10 switches between the summary and the opcode trace. Esc cancels preparation or returns to the menu. The VCS entry starts the existing `MPACK4` game.

## Runtime layout

| Owner | Responsibility |
|---|---|
| [Core](../src/Core/Story.h) | `eStory` selects an immutable `tStoryProfile`. Each session owns its script image, VM and log. |
| [Game/VCS](../src/Game/VCS) and [Game/LCS](../src/Game/LCS) | Define the release hashes, mission table dimensions, script IDs, operand forms and mappings to `scm::eOperation`. |
| [Scripts](../src/Scripts) | Read the original image or verified segments, decode instructions, schedule threads, apply VM operations and dispatch common host commands. VCS retains its game-specific command handlers. |
| [Streaming](../src/Streaming) | Bind names to resource IDs and read archive members. Only the script image interprets the SCM model table and its negative operands. |
| [Platform/SA](../src/Platform/SA) | Translate to SA's command enum, call the engine and collect outputs. Native addresses stay here. |
| [Frontend](../src/Frontend/Frontend.cpp) | Find free SALF rows at runtime, serialize preparation, join the worker and run the diagnostic on the game thread. The LCS row uses a temporary menu identifier. It never activates a mission pack. |

Both games use `SALF.STORIES.asi`. The early display helper `VCSDisplay.asi` and VCS Mod Loader plugin keep their existing interfaces. The VCS save tag, pack ID and `update/gtavcs` layout stay unchanged. LCS owns its assets under `update/gtalcs`. Its frontend startup creates no world, player or save.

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

The VCS run requires an installed VCS pack. Omit the second launch and `--vcs-log` for an LCS-only check. The LCS launcher rejects `-Prepare` and gameplay modes. Keep LCS results in `build/reports/lcs/<pid>-<tick>.log` separate from the [VCS progress workbook](progress.md).

* **LCS strict startup** follows the original jumps and `SCRIPT_NAME`. The stats commands `0431` and `0312` must write 111 and 171 to SA. The original script sets the wanted limit to four and starts a fade. Its retail and multiplayer queries use the release profile and session mode. It initializes variables, registers six taxi pickup points and launches `INITOB`. The first missing operation is `02A0 CREATE_OBJECT_NO_OFFSET` at `0x42950`. The instruction pointer remains there and no object handle is written. The frontend restores the temporary engine state.
* **LCS isolated checks** run only under `-LcsTest`. A separate VM reads original commands for fading, normal and inverted predicates, both branch outcomes and the two clock outputs. The frontend clock may be zero. These checks leave the stopped startup thread untouched. The driver also cancels once, reopens twice, toggles the opcode view and checks the menu state after exit.
* **VCS strict startup** records the original `00C9` fade and checks `005A` against SA's clock in an isolated call under `-VerifyCommands`. Mission completion requires separate strict gameplay evidence.

## Adding a command

1. Check the source release, original instruction boundaries, argument tags, outputs and branch targets. Inspect both catalogs with `scm.exe --title vcs catalog` and `scm.exe --title lcs catalog`. For example, LCS `00BF` shares clock semantics with VCS `005A`. Identical numeric IDs can have different meanings.
2. Bind the native enum in the game's `ScriptFormat.cpp`. Use `Unknown` for unverified layouts and `Missing` for decoded commands without semantics. Sanny Builder metadata alone cannot authorize execution. LCS never enters the VCS numeric switch.
3. Implement verified behavior once in the VM or [shared handlers](../src/Scripts/CommandsShared.cpp). Keep game-specific behavior local. Permit a handler in [frontend startup](../src/Frontend/ScriptDiagnostic.cpp) only when its required services and state restoration have been verified.
4. Add original-script and failure-path tests. Update [the log checker](../tools/Validation/check_stories.py) with the new observed boundary when support advances. Never skip an instruction to reach a later test.
