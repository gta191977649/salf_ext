# Running the SALF VCS test build

Double-click [Start-VCS.cmd](../Start-VCS.cmd) and choose Vice City Stories in SALF. The launcher starts the standalone sandbox in `build\sandbox`. The installed development copy already contains the converted data.

From PowerShell, use the following commands to go directly to VCS.

```powershell
Set-Location -LiteralPath 'D:\dev\salf_ext'
.\run.ps1 -AutoVCS
```

Startup logo cards and movies are skipped by default. The story still runs. Use `-ShowLogos` to restore the hardware splash cards for one launch. Press F10 for the Console and SCM Opcodes tabs. Both follow the game window's DPI and fit the available viewport.

Close the sandbox before rebuilding. Use `.\run.ps1 -Build -Test -NoLaunch` to build with Ninja, install the plugin to the sandbox, and run offline tests.

## Playing the demo

Press Space or Enter to skip the current part of the opening, or Backspace to request a skip through the handoff. Use WASD after the third-person camera returns. Walk under yellow arrows to use [entrances](world.md). See [manual saves](saves.md) for the barracks disk and VCS slots.

In a vehicle, use the bracket keys or mouse wheel to tune the radio. Station names come from `AMERICAN.GXT`. The sandbox mutes the host music bus and uses the game's music volume for VCS radio. The [pager](pager.md) uses the original PS2 HUD and font textures.

## F10 console

Both launchers start with F10 closed. The [imgui-console](https://github.com/rmxbalanque/imgui-console) window opens on Console for serious errors and command replies. Press Enter to submit, Tab to complete, and Up or Down for history. Click SCM Opcodes or press F7 to switch tabs. Filter by text and select a row for details. F6 pauses table updates while the game and statistics continue. F8 exports `build/opcodes.tsv`.

| Command | Action |
|---|---|
| `help`, `clear` | List commands or clear output. |
| `stats`, `threads`, `pos` | Inspect counts, threads, or player position. |
| `op 028E` | Show the first call, latest address, and hit count. |
| `handled`, `missing`, `unknown`, `faults` | List handled calls, missing handlers, unknown signatures, or execution faults. |
| `watch 0377`, `watch MISSING` | Filter the live table by hexadecimal ID or status. |
| `freeze`, `live`, `dump` | Pause the table, resume and clear filters, or export statistics. |
| `model 252` | Look up a VCS model's SA slot. |
| `radio`, `tune 8` | Inspect or change stations in a vehicle. Stations use 0–8. Select 9 for silence. |
| `timecyc`, `weather 4`, `weather -1` | Inspect weather, force a VCS ID, or resume natural changes. |
| `skip` | Request a skip of the current opening sequence. |

The table records ID, status, command, hit count, thread, mission, and latest script offset. Totals group calls by opcode and status. VM identifies interpreter execution. HOST identifies engine handlers, including approximations. MISSING indicates a decoded call without an implementation. See [script errors](#script-errors-during-play).

## Opening regression commands

Run one session at a time. Normal launches do not automate input or capture frames. Probe frames go to `build\sandbox\probe`. A preview cannot qualify as a full opening run.

| Command | Scope |
|---|---|
| `.\run.ps1 -Probe` | Play the full opening, capture frames, and simulate 780 ms of forward movement two seconds after control returns. |
| `.\run.ps1 -MissionTail` | Start the office at second 138 and check the handoff and movement. |
| `.\tools\verify_opening.ps1` | Wait for player control and write `build\opening-verification.json` without closing the game. |
| `python -B tools/check_run.py` | Check event order. Add `--require-input` for movement and ground checks after a full run. |
| `python -B tools/sandbox.py --verify` | Compare original game and save snapshots, including later user changes. |
| `build\scm.exe scan build/disc 7` | Scan the segments and print the disassembly of segment 7. |

See the [host guide](host.md) for streaming isolation and logs, [weather checks](pc-assets.md) for timecycle tests, and [world checks](world.md) for entrance coverage.

## Switch to VCS in a running game

Run `./run.ps1 -SwitchTest VC` from PowerShell. Use `III` or `SA` to test another starting title.
The probe starts a new game in that title, opens the pause menu, selects VCS, confirms the
new game and requests the normal cutscene skips. It keeps the same process and does not load a save.
The test leaves the sandbox running. Close it before starting another test.

Check the latest PID in `build/sandbox/host.log`. The original title must reach its first idle
frame before the switch. Expect `PACK world id=4`, a deferred player start, then one
`INIT player ready` following the restart. In `build/runtime.log`, verify `GROUND handoff`,
unlocked controls and a position change after the short forward input. This tests entry into
the first mission, without completing it.

For a cross-title load, run `./run.ps1 -SwitchTest VC -SaveTest reload` for slot 1 or
`./run.ps1 -SwitchTest VC -SaveTest resume` for slot 8. Use an existing test save under
`build/save-regression`. The probe starts the chosen title, opens Load Game from pause,
selects VCS and accepts the native confirmation. Check the source save prefix, the chosen
slot and `INIT restart pending=1` in the same process. Check `SAVE restored`, the first
`GROUND handoff` location before movement, and `SAVE verify` against the slot. The opening
must stay inactive and the file digest must remain unchanged.

## Return from VCS to a native title

Run `./run.ps1 -SwitchTest VC -FromVCS -SwitchCycles 4 -BackgroundTest` to measure repeated
switches in one sandbox process. Omit `-SwitchCycles` for a single transfer. The probe waits
for VCS player control, opens the pause menu and cancels the first native confirmation.
It verifies that VCS stayed active, then selects the title again and confirms. It skips
cutscenes and leaves the final game running.

In the latest process section of `build/sandbox/host.log`, check for one `PACK VCS unmounted`
per departure, followed by advancing frames and time with the destination save prefix
(`GTAVCsf` for VC). VCS file redirects must stay inactive until the next VCS selection.
Check `PACK text closed=1` for mission pack text reads and `TXD retired` for outgoing
texture dictionaries released after restart. The `SWITCH TEST slots` samples count active
slots and dictionaries outside the pool. Compare samples for the same title. An external
dictionary can be legitimate, but its count should not increase on each round trip.
Each `SWITCH TEST native ready` sample records process private memory in KiB, open handles
and default heap usage after seven seconds in the native game. A rising baseline needs
investigation. The process counters include the engine and graphics driver.

## Strict campaign test

Start in the repository root with an idle sandbox. Refresh the pose bank after changing the converted animation groups. This step reads the verified US disc and replaces only the script animation member and its lookup table in the lab.

```powershell
python -B -m tools.Assets.cast --refresh-lab-poses
ninja -j8 all headers test
.\run.ps1 -Build -DebugConsole -CampaignTest
```

The campaign driver selects strict mode and starts a new game. It skips scenes, travels to script markers, enters vehicles, and directs the player's combat tasks using the current inventory. The resident script chooses which contacts become available. The original mission bytecode determines success, rewards, and cleanup.

Collecting a save pickup invokes the PS2 save routine. In the campaign lab, the resulting save goes to `build/campaign-lab/GTAVCSsf1.b`. Use `.\run.ps1 -DebugConsole -CampaignResume` to exercise later contacts. A resumed session never qualifies as continuous new-game evidence.

### Campaign controls

Write one ASCII command to `build/campaign.in` during a campaign test. Wait for the file to disappear before sending the next command. The driver reads commands on controllable frames. Use live handles from the current session.

| Command | Effect |
| --- | --- |
| `status` | Log mission threads, object health, characters, leaders, tasks, seats, vehicle positions, headings and fork travel. |
| `hold`, `continue` | Pause or resume automatic travel to contacts and friendly characters. Script coordinate markers remain active. |
| `travel <x> <y> <z>`, `approach <ped>` | Move the player or their vehicle to a point or near a character. |
| `ground <x> <y> <z>` | Probe loaded collision at a point without moving. |
| `door`, `pickup` | Approach a nearby open entrance or active save icon in the current area. |
| `enter <vehicle>`, `leave` | Board an available driver seat or get out. |
| `jack <vehicle>` | Ask SA to enter using its normal door and occupant tasks. |
| `tail <vehicle>`, `follow <vehicle>` | Follow at drive-by or longer range. Use `tail -1` to stop following. |
| `block <vehicle>`, `ram <vehicle>` | Pull across a moving vehicle's path or approach it in the player's vehicle. |
| `heading <degrees>`, `speed <value>` | Set the current vehicle's heading or forward speed. |
| `fork <axis>` | Hold the right stick vertically. Use -128 to raise, 128 to lower and 0 to release. |
| `fire <x> <y> <z> [milliseconds]` | Aim and fire using the player's actual ammunition. |
| `press <button>` | Supply one SA controller sample for buttons 4 through 19, including scripted menus. |

For long trips with followers the driver looks for a nearby vehicle with an empty driver seat and enough passenger capacity. It waits for followers to board through their own SA tasks. If a parked vehicle blocks a door, move the player vehicle a short distance and check `aboard` in the next `status` sample. A new travel command replaces the pending destination.

The combat driver checks loaded ground and line of sight before trying another firing position. Its movement, aiming and boarding assists only run in the lab. Check damage, ammunition and target state in `TEST target` records.

For isolated testing, use `preview <segment index>` in the campaign lab while outside and between missions. This starts the original segment directly. The session cannot write a campaign checkpoint and its trace cannot qualify as a story run. No contact unlocks or prerequisite globals are supplied.

For intermediate approach checks, compare the latest `TEST approach mission marker` with the player bounds in the active mission's `0080` trace. If travel to the final marker skipped the entrance, use `travel` with the approach centre and marker height. Use `hold` before the requested last registration to keep the driver from travelling to another contact. In the forklift test, approach with lowered forks, align the vehicle, then raise the blades before approaching the truck. Only the player's vehicle is moved by the test commands. The script checks actual cargo positions and performs loading and cleanup.

For a checkpoint run, pass its log and the expected registration to the verifier. Use the separate preview option for a direct launch. Both check the script bytes, mission completion call, any payment, registration, progress, cleanup and final cue. Neither counts toward a fresh campaign.

```powershell
python -B -m tools.Validation.story build/strict-phil/PHI_A01.log --require-resumed PHI_A01
python -B -m tools.Validation.story build/strict-phil/PHI_A04-preview.log --require-preview PHI_A04
```

Run the verifier after the final completion cue has finished and before starting another lab. The three-mission check expects exactly three registrations. The Jerry and Phil check validates twelve registrations on the direct story route. It requires all seven Jerry and Phil missions plus Marty 1 through 5, which unlock Phil 4. It checks each contact in order and rejects previews, resumes and failed attempts.

```powershell
python -B -m tools.Validation.story --require-first-three
python -B -m tools.Validation.story --require-jerry-phil
```

A static inventory verifies that each command has a dispatcher. It cannot verify every parameter variant, native behavior, optional branch, or cutscene.

## Test snapshots

Scripted tests reuse `build/sandbox/probe`. The next test removes only numbered BMP frames in that directory. Run the matching validator or copy any frames you want to keep before starting another test. Normal play leaves snapshots alone. The launcher no longer creates timestamped copies of the entire directory.

## Loading screens

The shared startup screen keeps SALF's native artwork even when logo cards are skipped. Selecting VCS starts the installer check, which can show the VCS title from `SPLASH/LOADSC0.XTX`. Once the frontend activates the VCS mission pack, gameplay loading chooses a starting image from `LOADSC1` through `LOADSC11`. The remaining slots follow disc order and wrap around. SA controls the progress bar, draw rectangle, transition alpha and timing. The plugin leaves the SA sprite textures in place and releases the VCS dictionaries after the last draw.

The installer writes one PC dictionary per image in `update/gtavcs/txd/loadscN.txd`. Existing installations without this directory can add the dictionaries by placing the US disc at `update/gtavcs/gtavcs.iso` and selecting VCS once. An existing installation can still launch without the ISO. A missing texture falls back to the SA sprite. The gameplay loading screen also checks the selected VCS Mod Loader overrides.

## In-game command line

Press T during gameplay to open a single-line prompt on the left. Enter executes a command and returns control to the game. Esc discards the line. F10 opens the full console with its own draft. The quick prompt shares the imgui-console command registry and history.

The debug launcher enables the live message feed. The regular launcher keeps automatic messages off until you enter `feed on`. Command responses are available in either mode.

| Command | Effect |
| --- | --- |
| `op 028E` | Inspect a command by ID. |
| `watch GET_PAD_STATE` | Count matching live calls by script thread name. Hex IDs work too. |
| `live` | Stop watching and reset the opcode table filter. |
| `feed on` | Show module warnings, errors, script diagnostics and confirmed element creation. |
| `feed off` | Hide automatic messages and stop watching. |
| `clear` | Clear console history on screen and the quick feed when entered from T. |

The feed shows up to ten lines within 34% of the screen height. Warnings are orange, errors red and successful
element creation green. Repeated messages update their count in place, including interleaved messages.
Script creation events use the command, thread and instruction address so a loop creating many handles
does not flood the screen. Commands without a verifiable output handle do not produce a success message.
Each line expires ten seconds after its last update, including a two-second fade. F10 and F8 retain full
opcode counts independently of the bounded display.

- Press Page Up or Page Down to recall the last 128 messages. Faded history returns over 180 ms. Each page scrolls for 260 ms along a cubic Bézier curve. Changing direction starts at the current position. New messages do not move the page you are reading.
- Press End with the input closed, page down past the newest page, or wait ten seconds to return to live messages.
- In T or F10, each Up or Down press moves one command. Down past the newest command restores the draft.
- The debug launcher shows a green pixel FPS counter at the upper right. Use `fps off` or `fps on`. The counter samples presented frames every half second.

### Logging from a module

Include `Debug/DebugLog.h` and use `CDebugLog::Warning(message)`, `CDebugLog::Error(message)` or
`CDebugLog::Created(element)` for direct display. The queue accepts messages from worker threads.
Only the render thread touches the feed. Use stable text for repeat counts. Keep per-instance details
such as handles in the file log. The host logger and the runtime stream already forward tagged
`WARNING` and `ERROR` lines. Choose one route per event. The script observer supplies opcode diagnostics
and verified creation events. Closing the VCS session clears pending messages.

Run `./run.ps1 -ConsoleTest -DebugConsole -BackgroundTest` and wait for `UI_TEST end` in
`build/runtime.log`. Run `python -B -m tools.Validation.check_console` to verify routing, repeat
counts, history, expiry and F10. The automated probe submits test warnings and an error.

## Command lookup

The development build reads the Sanny Builder `vcs_ps2` mode and the common definitions inherited from `vcs_psp`. The JSON library supplies explicit command names. Other names come from the INI mnemonic. Operator expressions use typed names and opcode IDs. Shared mnemonics use their subcommand or ID for disambiguation.

`ninja install` refreshes `data/opcodes.txt` and `data/opcode_aliases.txt` in the sandbox pack. The runtime reads these two files without opening Sanny Builder. F10 accepts a hexadecimal opcode, a command name in either case or a C++ name with the `COMMAND_` prefix. Negation keeps the base command identity. F8 exports the Sanny names in `build/opcodes.tsv`.

- `op SET_RADIO_CHANNEL` and `op 028E` inspect the same command.
- `watch GET_PAD_STATE` filters the live table. Enter `live` to reset it.
- `warning ADD_ONE_OFF_SOUND` lists matching warnings.
- `op 8474` shows the Sanny label and the PS2 runtime alias. See [pager behavior](pager.md).

## Gameplay NPC checks

Run `.\run.ps1 -DebugConsole -PedTest` in a separate lab session. Once `PED_TEST end` appears in `build/runtime.log`, run `python -B -m tools.Validation.check_peds`. The probe compares the head-relative jaw transform for three models during idle, speech, a VCS gesture and walking. The converter changes the gameplay jaw frame and inverse bind together, and maps animation keys to the native SA idle pose. Cutscene rigs keep their own animation path.

## Script errors during play

Both launchers use gameplay mode. Check the `mode=gameplay` line in `build/runtime.log`. F10 stays closed until you open it.

- A missing one-off sound, message, pager notification or other explicitly listed notification is logged as `MISSING`. Execution continues without inventing a comparison result.
- After the player gains control, an unsupported command or unknown signature in a separately launched resident worker can suspend that worker at the original instruction. Other scripts continue. Its feature may remain unavailable for the session. Use F10 and enter `threads` to find `SUSPENDED` workers. Use `missing` and `unknown` for command details.
- A blocking command in the main script or a mission and its children still freezes the game for inspection. The same applies to invalid script data and execution faults. Worker isolation is disabled during startup, cutscenes and save restoration.

The Severity column in F10 and the final column of the TSV record the action for each invocation. Missing calls remain visible as MISSING. The log records the first continuation at each opcode and address. Later calls still increase the hit count.

| Level | Gameplay behavior |
|---|---|
| INFO | Consume the original operands of a verified empty PS2 operation and continue. |
| WARNING | Continue with the reviewed fallback. For example, a missing mission completion cue closes the failed audio resource without changing the award. |
| ERROR | Preserve the state of an independent worker. Escalate to FATAL when the thread owns a protected objective, player control or mission state. |
| FATAL | Stop at the original instruction and keep the trace for inspection. |

Enter `warnings`, `warning 00D9`, `errors` or `fatal` in F10 to inspect recorded events. Use `strict on` and `strict off` to change how future calls are handled during ordinary play. This cannot resume suspended workers or unlock an assertion.

Use `.\run.ps1 -AutoVCS -DebugConsole -Strict` to stop on the first unsupported command. Explicit strict launches and automated probes lock the policy. Only strict runs qualify for story progression checks.

The [review ledger](../src/Scripts/ScriptOpcodePolicy.csv) feeds both Ninja and the Excel tracker. The Gap rows describe unimplemented commands. Variant rows cover unsupported inputs for registered handlers. A static review identifies the safest failure response but does not verify every branch. Use `python -B -m tools.Validation.opcode_audit` to rebuild the inventory. Supply `--run` with a verified strict archive from the same ASI to include runtime counts. The workbook builder in `tools/Validation/opcode_workbook.mjs` takes the inventory JSON, a fresh output path and the previous workbook to retain status, owner and notes by ID.

Run `.\run.ps1 -DebugConsole -PagerTest` to check both signs of the original vehicle upright instruction against a live parked vehicle. A separate gameplay VM then replays the missing-handler case with the same vehicle. Look for `upright=1 inverted=0`, `SCM_TEST isolated worker suspended, main advanced, console=0` and `PAGER_TEST passed` in the runtime log.

## Checking camera and animation timing

```powershell
.\run.ps1 -OfficeAt 36 -TraceOnly
```

This is a standalone preview of the office scene. It skips earlier scenes and holds the final pose. Choose a start time from 0 to 139 seconds. The trace records each applied FOV, the requested and observed animation times, and the head and right-hand positions of the two speakers. Omit `-TraceOnly` to capture the usual office screenshots as well.

When `build\runtime.log` reaches `OFFICE frame=8412`, run the following command from the project directory before starting another session.

```powershell
python -B -m tools.Validation.check_camera --poses --require-end
```

The checker uses the latest session in `build\sandbox\host.log` and the independent local camera reference at `build\cinematics\jera1\camera.bin`. It checks consecutive updates even when several renders fall within the same 60 Hz source interval. A preview does not exercise the normal mission handoff. Use `.\run.ps1 -MissionTail` for that transition.

To compare two render rates, keep the first run's host log and pass its path with `--compare` when checking the second run. Use the higher-rate recording as the reference. The checker aligns fractional source times and reports head and right-hand distances in millimetres over the shared interval. The measurements cover two bones per actor.

## Checking objective markers

Run `.\run.ps1 -MissionTest -MenuTest`. The test skips the opening, boards the bike and moves the player between destinations. It pauses outside the airport and approaches Fort Baxter at the radar point. The original mission script performs the location checks, changes objectives and awards the reward. Let the airport dialogue play.

When `build\runtime.log` reaches `GROUND after-exit`, run `python -B -m tools.Validation.check_mission`. The checker compares active SA cylinders against the PS2 script coordinates, checks the bike and entrance arrows, then verifies safehouse exit cleanup and the next mission start. The report and captured frames are in `build\mission-test`.

An explicit script sphere owns its radius and lifetime. A highlighted location uses the smaller horizontal half-extent for its cylinder. SA still tests the complete scripted volume. When a mission only supplies a coordinate blip, the renderer uses SA's contact point radius of 2 units. A blip explicitly set to radar only has no fallback cylinder. These display choices do not change the mission conditions.

For a separate test of the location commands, run `.\run.ps1 -Smoke`. After `SMOKE end` in the runtime log, run `python -B -m tools.Validation.check_smoke`. This exercises the SA parameter mappings and comparison flags with live entities. It does not play through later missions.

## Checking the convoy

Run `.\run.ps1 -Probe` and wait until the truck has stopped. Then run `python -B -m tools.Validation.check_wheels`. This checks wheel rotation, locks, and slip over the drive. SA uses four physics wheel states even for a three-axle truck. The model test checks all six attachment points separately.

The development converter reads the vehicle's wheel ID and front and rear scale fields from the PS2 model record. The wheel mesh and tyre texture come from the resident simple model in GAME.DTZ. SA duplicates the front wheel atomic at the other wheel mounts. Vehicles with different front and rear sizes still share one visual mesh. The IDE preserves both axle sizes. Rebuild these assets through the development converter and keep the original ISO and SA archives intact.
