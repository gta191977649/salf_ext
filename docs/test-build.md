# Running the San Andreas Stories Runtime test build

## Playing while a test is running

Double-click [Play-VCS.cmd](../Play-VCS.cmd) or [Play-LCS.cmd](../Play-LCS.cmd) for a manual debug session. The PowerShell equivalents are `.\run.ps1 -Play VCS` and `.\run.ps1 -Play LCS`. Each launch starts another process using the installed `build\sandbox\SASR.exe`, plugin and game assets. Both shortcuts enable the live T feed and FPS display. Neither starts an input driver.

The first window of each title uses `build\sandbox\vcs-play` or `build\sandbox\lcs-play`. Additional windows use the first free numbered directory, starting at `vcs-play-2` or `lcs-play-2`. The window caption identifies the slot. Each directory retains its own host and runtime logs, opcode exports, and `userfiles` with saves, native settings and SASR graphics preferences. Reopening a free slot reuses its saves. The engine generates the small MPACK bootstrap in that profile. Game archives and third-party plugins remain shared, including their own configuration files.

Install or repair the desired title in the main sandbox before starting these sessions. The shared executable accepts `-stories-multi` to reserve a private slot. A second direct launch also reserves one when the main profile is occupied. Close sessions using that executable before replacing installed binaries with `ninja install`. The separate LCS Drive test lab keeps its own deployment.

Use the following command to run an LCS new game on an unshown desktop. It uses the separate `build\sandbox\drive` directory and never switches the foreground desktop.

```powershell
.\tools\Build\Start-LcsLab.ps1 -Drive -BackgroundTest -Approach
```

The driver uses the local Space key handler for skippable cutscenes. `-Approach` moves the player or vehicle near the current objective, preserves nearby follower offsets and supplies controller input for the final approach. Without `-Approach` the driver uses only controller inputs and can get stuck on obstacles. Omit `-BackgroundTest` to watch a test in the `SASR LCS Drive` window.

After one registration the driver stops following new contacts by default. `-ContinueStory` follows available contact markers and `-Limit 2` stops following them after two registrations. `-Failure` stages a hazard on the first attempt. `-FailureAt 2` requests a hazard after one successful registration, then stops following contacts after a successful retry. These numbers count registrations from a new game. The script determines which mission starts, how it responds to the event and whether it offers a retry.

The driver can place a driven vehicle or nearby follower above water. During an on-foot encounter with a red mission marker it can instead stage a fall. A fall alone does not qualify as a death. For combat the driver selects joypad aiming while holding the target button in the Drive process. `PAD_COMBAT` records both health readings, distance and camera angle. The driver never changes saved controller settings.

Inspect `build\sandbox\drive\lcs-runtime.log` for the mode, input samples, script events and remaining owned resources. See [LCS mission checks](lcs-validation.md) for the regression matrix. [Progress tracking](progress.md) separates assisted runs from input-only runs and strict gameplay. Skipped scenes do not verify full playback.

## Main sandbox launchers

Double-click [Start-LCS.cmd](../Start-LCS.cmd) to build and install the sandbox plugin and start the LCS story through the New Game menu. This runs `run.ps1 -Build -LcsStoryTest` with strict script dispatch and the debug console. Close any existing sandbox instance first.

Double-click [Start-Stories.cmd](../Start-Stories.cmd) to open the standalone sandbox in `build\sandbox`. Choose **Liberty City Stories - SCM verification** from a fresh New Game menu for the [script-only test](stories.md). Press F10 to switch views and Esc to return. This path does not convert LCS assets.

For the playable VCS demo, choose **Grand Theft Auto: Vice City Stories**. The remaining gameplay instructions apply to the prepared VCS world.

From PowerShell, use the following commands to go directly to VCS.

```powershell
Set-Location -LiteralPath 'D:\dev\salf_ext'
.\run.ps1 -AutoVCS
```

Startup logo cards and movies are skipped by default. The story still runs. Use `-ShowLogos` to restore the hardware splash cards for one launch. Enable **SALF SETTINGS → DEBUG MODE** and press F10 for the Console and SCM Opcodes tabs. Both follow the game window's DPI and fit the available viewport.

Close the sandbox before rebuilding. Use `.\run.ps1 -Build -Test -NoLaunch` to build with Ninja, install the plugin to the sandbox, and run offline tests.

## Playing the demo

Press Space or Enter to skip the current part of the opening, or Backspace to request a skip through the handoff. Use WASD after the third-person camera returns. Walk under yellow arrows to use [entrances](world.md). See [manual saves](saves.md) for the barracks disk and VCS slots.

In a vehicle, use the bracket keys or SA's next and previous station controls. [Stories radio](radio.md) uses the SA music volume and reads each game's own station names. The [pager](pager.md) uses the original PS2 HUD and font textures.

## F10 console

Open **SCM Debugger** for [breakpoints, single stepping, variable watches and entity history](scm-debugger.md).

Both launchers start with F10 closed. The [imgui-console](https://github.com/rmxbalanque/imgui-console) window opens on Console for serious errors and command replies. Press Enter to submit, Tab to complete, and Up or Down for history. Click SCM Opcodes or press F7 to switch tabs. Filter by text and select a row for details. F6 pauses table updates while the game and statistics continue. F8 exports `build/opcodes.tsv` for VCS and `build/lcs-opcodes.tsv` for LCS.

| Command | Action |
|---|---|
| `help`, `clear` | List commands or clear output. |
| `stats`, `threads`, `pos` | Inspect counts, threads, or player position. |
| `trace 123` | Open SCM Debugger at event 123 in the current session. The number identifies one execution, even if the same instruction ran many times. |
| `player`, `peds`, `ped 257`, `cars`, `veh 257` | List scripted actors and vehicles or inspect a live pool handle. |
| `remote`, `hud`, `ground` | Inspect remote vehicle input, script HUD visibility or floor collision. |
| `global 677`, `local 0` | Read a global or an absolute local slot of the active mission as an integer and float. |
| `subtitle DIA5C02` | Preview a short GXT line through the native SA message queue for five seconds. This replaces the current subtitle. |
| `op 028E` | Show the first call, latest address, and hit count. |
| `handled`, `missing`, `unknown`, `faults` | List handled calls, missing handlers, unknown signatures, or execution faults. |
| `watch 0377`, `watch MISSING` | Filter the live table by hexadecimal ID or status. |
| `freeze`, `live`, `dump` | Pause the table, resume and clear filters, or export statistics. |
| `model 252` | Look up a VCS model's SA slot. |
| `radio`, `tune 8` | Inspect or change stations in a vehicle. VCS uses 0–8 and 9 for off. LCS uses 0–9 and 10 for off. |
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

## Switching between Stories games

Use New Game in the pause menu to select the other Stories title. The current world stays active while
the package is checked. Cancel the native confirmation to return to the old game. Confirm to let SALF
reload the new world's default list, world list and mission pack. Only the isolated LCS installer audit
and script diagnostic require the startup menu.

Run `.\run.ps1 -SwitchTest LCS` in the foreground with both games installed. The probe cancels once,
then starts LCS from VCS and returns to VCS in the same process. It uses the normal skip input where
available. Wait for `STORIES TEST end` in `build/sandbox/host.log`. Before the next launch, run
`python -B -m tools.Validation.check_console --switch`. This checks the two native world restarts,
`T` input, the actual `CREATE_PLAYER` operation in each title, the test error, F10, F7, the two opcode
exports, and FPS in the captured frames. The probe does not establish any mission completion.

## SA script and player progression isolation

Set `$env:STORIES_RULES_TEST = '1'` in a dedicated PowerShell window. Run
`.\run.ps1 -SwitchTest LCS`, then run `.\run.ps1 -SwitchTest SA -FromVCS -SwitchCycles 2` in a fresh sandbox
process. Check `build/sandbox/host.log` for each process. The first test should report
`RULES pack=4`, `RULES pack=5`, then pack 4 again. The second should include
`RULES native` while playing SA and a new pack 4 report after returning.

The probe reads the installed call destinations, invokes hunger, weapon hit, sprint and
vital panel handlers, and checks all eleven firearm skill queries against the standard
tier. A Stories pass requires stable float stats and training counters, unchanged hours
without food, a hidden vital panel and an empty SA script list. Native samples only read
the current skill, hunger and script list. The check leaves the game clock and player
health alone. It does not establish a natural two-day playthrough or mission completion.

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

## Exit and repeated title switches

Use an idle sandbox and both installed packages. In a dedicated PowerShell session run

```powershell
ninja all headers install
$env:STORIES_EXIT_TEST = '1'
$env:STORIES_HEAP_TEST = '1'
$child = .\run.ps1 -SwitchTest LCS -SwitchCycles 4 -BackgroundTest | Where-Object { $_.Id }
$game = Get-Process -Id $child.Id
if ($game.Path -ne $child.Path) { throw 'Unexpected sandbox path' }
$null = $game.Handle
if (!$game.WaitForExit(420000) -or $game.ExitCode -ne 0) { throw 'Sandbox exit failed' }
python -B -m tools.Validation.check_console --switch
Remove-Item Env:STORIES_EXIT_TEST, Env:STORIES_HEAP_TEST
```

The exit probe posts a normal quit request from the game thread after the last switch.
Use the same flags and wait procedure with `-SwitchTest SA -FromVCS -SwitchCycles 2 -BackgroundTest`
to finish in SA, or `-LcsStoryTest -Probe -BackgroundTest` to quit with both train lines active.
Only the LCS round trip uses the console validator. On the stock sandbox, check the following
ownership changes on each confirmed switch and on the final Stories shutdown.

- `TXD grass refs=2` leaves one dictionary reference and one plant manager reference after
  all grass models have been destroyed.
- `TXD queued shadows` counts pending draws discarded before the old textures are released.
- `TXD FX` must report `unmatched=0`.
- `TXD dirt retired` is zero at first startup and 16 when the next world replaces the dirt table.

For a direct LCS exit, check for both
`RAIL restored` lines in reverse order before `PACK released id=5`. Confirm one
`EXIT session released` followed by the game and audio shutdown returns. Quitting from
the startup menu skips game shutdown. A successful exit also requires a zero process exit code.

The optional heap probe validates the default process heap and writes allocation counts by size
to `build/heap-<pid>-<title>-<cycle>.tsv`. Compare matching titles after the first round trip.
The two PCM banks can remain resident across switches while native audio channels borrow their
buffers. Final shutdown releases them after the host audio engine returns. A valid heap and
stable texture counts alone cannot rule out leaks or out-of-bounds access.

After the heap-profiled LCS round trip and a zero exit code, run
`python -B -m tools.Validation.check_memory`. Add `--drive` for a run in
`build/sandbox/drive`. The checker validates the latest process, session and
rail teardown order, native D3D cache clears and per-sample heap totals.
The initialized slot count can grow as new formats appear. Every world shutdown
must log zero remaining cached textures. Use at least four round trips for
trend comparisons. For each title, `recurringBytes` excludes the cold sample
and sums the smallest positive increase per allocation size across all remaining
intervals. A size that shrinks or stays flat in any interval contributes zero.
The metric describes allocation trends and cannot identify individual objects.

## Strict campaign test

Start in the repository root with an idle sandbox. Refresh the pose bank after changing the converted animation groups. This step reads the verified US disc and replaces only the script animation member and its lookup table in the lab.

```powershell
python -B -m tools.Assets.cast --refresh-lab-poses
ninja -j8 all headers test
.\run.ps1 -Build -DebugConsole -CampaignTest
```

The campaign driver selects strict mode and starts a new game. It skips scenes, travels to script markers, enters vehicles, and directs the player's combat tasks using the current inventory. The resident script chooses which contacts become available. The original mission bytecode determines success, rewards, and cleanup.

Campaign combat can include assisted aim, relocation to an open firing position and shots fired through SA's native `CWeapon::Fire` with the player's equipped weapon. The passenger driver only fires an equipped submachine gun. The engine handles magazine state, collisions, damage and death. A strict campaign pass with this assistance verifies script progression. It does not establish unassisted difficulty, manual aiming or controller behavior.

Collecting a save pickup invokes the PS2 save routine. In the campaign lab, the resulting save goes to `build/campaign-lab/GTAVCSsf1.b`. Use `.\run.ps1 -DebugConsole -CampaignResume` to exercise later contacts. A resumed session never qualifies as continuous new-game evidence.

### Campaign controls

Write one ASCII command to `build/campaign.in` during a campaign test. Wait for the file to disappear before sending the next command. The driver reads commands on controllable frames. Use live handles from the current session.

| Command | Effect |
| --- | --- |
| `status` | Log mission threads, object health, characters, leaders, tasks, seats, vehicle positions, headings and fork travel. |
| `hold`, `continue` | Pause or resume automatic travel to contacts and friendly characters. Script coordinate markers remain active. |
| `shots script` | Keep scripted camera cuts and actor tasks running while skipping only motion-captured cutscenes. Sample the same telemetry as `shots on`. |
| `skipframe N` | Request the normal automatic campaign skip at the first motion-capture frame at or after N. The default is 180. Check the released frame in the log. |
| `inspect threads` | Log the active scripts, instruction pointers, wake times and suspension state without changing the VM. |
| `shots on`, `shots off` | Suspend or resume automatic scene skips during campaign testing. While enabled, log camera and actor positions, gesture weights and playback times, and capture up to 12 delayed frames of scripted shots. |
| `travel <x> <y> <z>`, `approach <ped>` | Move the player or their vehicle to a point or near a character. |
| `ground <x> <y> <z>` | Probe loaded collision at a point without moving. |
| `door`, `pickup` | Approach a nearby open entrance or active save icon in the current area. |
| `nearby` | List live vehicles within 150 game units, including parked vehicles and traffic. Each line gives the current handle, source model, driver, distance and position. Refresh the list after streaming or changing districts. |
| `enter <vehicle>`, `leave` | Board an available driver seat or get out. Use the current handle from `nearby`. Direct boarding counts as assistance. |
| `jack <vehicle>` | Ask SA to enter using its normal door and occupant tasks. |
| `animstyles` | Export the current SA animation style descriptors and move group bindings to `build/animstyles.tsv`. Run `ninja audit-animations` after collecting a fresh snapshot. |
| `engage PED`, `engage -1` | Prioritize a live opponent or return to blip selection. This also works on a vehicle occupant. The driver uses player movement, ammunition and SA shooting tasks. |
| `markers on`, `markers off` | Follow or ignore new coordinate blips and race checkpoints. Disable this before boarding when the destination appears alongside the vehicle. With markers off, explicit travel leaves followers to their own tasks and skips automatic escort vehicle selection. |
| `combat riders` | Include visible character blips on bikes and quads along with on-foot targets. The lab uses the streamed rider pose to choose a firing position. |
| `god on`, `god off` | Suppress SA damage events for the campaign test player across control changes. The default is off. Vehicles, other actors and scripted health changes remain active. Report runs using this command as assisted. |
| `combat on`, `combat off` | Enable or suspend automatic player attacks. Turn this off for a vehicle escape so the driver stays behind the wheel. Enemy AI and damage remain active. |
| `combat all`, `guard <x> <y> <z> <radius>` | Include hidden character target blips in combat assistance. Guard prioritizes opponents nearest the specified point inside the radius. Use `combat on` or `combat off` to clear both options. The player uses inventory weapons, including shotguns and melee weapons. |
| `hover x y z [m/s]`, `hovercar ref height`, `hoverobject ref height`, `hover off` | Pilot the current helicopter to a world point or above a live entity by adjusting flight velocity. The SA cable solver handles the payload. Use `press 17` to release it with default pad controls. |
| `airfire on [vehicle]`, `airfire off` | Aim the player's helicopter at an explicit vehicle or the nearest visible enemy character blip. SA fires the aircraft's own guns. Use `combat off` to stay in the pilot seat. |
| `hose on`, `hose off` | Aim and fire the native water cannon while driving a fire engine near active scripted fires. Steer or travel into range separately. |
| `tail <vehicle>`, `follow <vehicle> [metres] [height]` | Follow at drive-by range or trail a vehicle by 10 to 100 metres. The default gap is 16 metres. For a helicopter, optionally set a height of up to 100 metres above the other vehicle. Use `tail -1` to stop following. |
| `block <vehicle>`, `ram <vehicle>` | Pull across a moving vehicle's path or approach it in the player's vehicle. |
| `heading <degrees>`, `speed <value>` | Set the current vehicle's heading or forward speed. |
| `fork <axis>` | Hold the right stick vertically. Use -128 to raise, 128 to lower and 0 to release. |
| `fire <x> <y> <z> [milliseconds]` | Aim and fire using the player's actual ammunition. |
| `aim <ped>` | Ask SA to aim at a live character for six seconds. Use `press` separately for the recruit action. |
| `press <button> [ms]` | Hold SA pad button 4 through 19 for 100 ms by default. Use up to 15000 ms or zero to release it. Overlapping holds allow aiming and pressing the shutter. In the standard VCS layout, use 19 for the vehicle side mission toggle, 16 for Cross and 15 for Triangle. The numbers address physical buttons. Opcode `0377` uses a separate action index. |
| `equip <type>` | Select an SA weapon already in the on-foot player inventory. This does not grant ammunition. |
| `face <x> <y> <z>` | Turn the on-foot player towards a point and use SA's camera-behind-player command. While looking through a camera, launcher or scope, aim its viewfinder at the supplied point. The shutter and zoom use separate pad inputs. |

For long trips with followers the driver looks for a nearby vehicle with an empty driver seat and enough passenger capacity. It waits for followers to board through their own SA tasks. If a parked vehicle blocks a door, move the player vehicle a short distance and check `aboard` in the next `status` sample. A new travel command replaces the pending destination.

The combat driver checks loaded ground and line of sight before trying another firing position. Its movement, aiming and boarding assists only run in the lab. Check damage, ammunition and target state in `TEST target` records.

Run `python -B -m tools.Validation.check_scripted_shots build/runtime.log` after recording a campaign with `shots script`. The check compares sampled camera positions against the active SCM shot, checks actor positions and animation state, and counts vehicle-follow samples separately after a camera restore. A cut between samples can have zero observations. The counts describe sampled playback only. Verify registration and segment hashes separately with `python -B -m tools.Validation.story build/runtime.log --require-resumed LABEL` for a single mission resumed from a campaign checkpoint. For the vehicle branch of Jerry's last mission also run `python -B -m tools.Validation.check_base_return build/runtime.log`.

For isolated testing, use `preview <segment index>` in the campaign lab while outside and between missions. This starts the original segment directly. The session cannot write a campaign checkpoint and its trace cannot qualify as a story run. No contact unlocks or prerequisite globals are supplied.

For intermediate approach checks, compare the latest `TEST approach mission marker` with the player bounds in the active mission's `0080` trace. If travel to the final marker skipped the entrance, use `travel` with the approach centre and marker height. Use `hold` before the requested last registration to keep the driver from travelling to another contact. In the forklift test, approach with lowered forks, align the vehicle, then raise the blades before approaching the truck. Only the player's vehicle is moved by the test commands. The script checks actual cargo positions and performs loading and cleanup.

For a warehouse regression use `shots script` before driving to the warehouse. Request `status` while driving the forklift with lowered and raised forks. Finish all four deliveries and wait for the completion sound. Run `python -B -m tools.Validation.check_forklift build/runtime.log` before restarting the lab. The check covers the explosion, subsequent camera samples, vehicle health, fork travel, crate objectives and the raw SCM value sent to the HUD. A preview run cannot validate campaign progress.

The PHI_A02 bar measures temperature. The script changes it in response to conditions in the warehouse and may hide it during camera cuts. The US script also raises the lower bound by 0.015 per game tick. `ninja test` runs that section of the original mission in isolation at 30, 60, 90, 120, 144 and 240 render frames per second. With no external heat input the expected lower bound after 30 seconds is 13.5 and the displayed integer is 13. Do not compare two live runs solely by their final percentages if the routes or pickup times differ.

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

The installer writes one PC dictionary per image in `update/gtavcs/txd/loadscN.txd`. Existing installations without this directory can add the dictionaries by placing the US disc at `update/gtavcs/Grand Theft Auto - Vice City Stories (USA).iso` and selecting VCS once. An existing installation can still launch without the ISO. A missing texture falls back to the SA sprite. The gameplay loading screen also checks the selected VCS Mod Loader overrides.

## In-game command line

Press T during gameplay to open a single-line prompt on the left. Enter executes a command and returns control to the game. Esc discards the line. F10 opens the full console with its own draft. The quick prompt shares the imgui-console command registry and history.

Type a command prefix in either prompt and press Tab. A unique match that takes arguments adds a space.
If several names match, Tab cycles through them and a small hint shows the next choices. Holding Tab does not repeat.
For example, type `ca`, press Tab, type `inf`, then press Tab again to complete `car infernus`. Press Enter to run it.

Use `vn <name>` or `car <name>` outdoors while controlling the player. Vehicle names ignore case, hyphens and underscores.
Type a fragment such as `car fern` to find Infernus. If no fragment matches, the search accepts letters
in order (`car infrns`) or one spelling error in a query of at least four characters (`car inferuns`).
T and F10 preview matches while you type. Press Tab to cycle or Enter to spawn an exact or unique match.
An ambiguous query such as `car sa` lists choices without spawning a vehicle. Aliases share one result.
Press Tab after `vn ` to browse installed names. The unlocked vehicle drops sideways from five units ahead
and three units above the player. The command ignores road nodes, obstacles, ground and water, even
for boats. Existing vehicles can collide with the new one. The player stays in place and no
mission owns the new vehicle. Use `vid` for the original ID in the active title. For example, Infernus
is `vid 270` in VCS and `vid 142` in LCS. ID 205 selects Sanchez in VCS and PCJ600 in LCS.

T and F10 share the same commands. The editors and feed use a 16-pixel base font with display scaling.
Toggles and trainer actions use the native SA help box even with the feed disabled. Gameplay changes
are logged as `ASSIST debug` and disqualify a session from strict mission verification.

Use `kill enemy` while controlling the player. Type `ki`, press Tab, then press Tab again to complete the target. The command considers live characters owned by active mission scripts. It targets visible red character blips and unmarked characters explicitly tasked to attack the player on foot or in a drive-by. The player, direct followers, non-red targets and hidden-only markers are excluded. The count reports requests submitted to SA. Later spawns require another invocation. The original script checks deaths and handles mission progress. Objectives requiring a particular weapon, killer or vehicle destruction can remain open. Each request logs `ASSIST kill enemy` and excludes the session from strict mission evidence.

Both titles share the T console and live message feed. The regular menu launcher reads `[General]` → `DebugMode` in `scripts\SASR.ini` and defaults to Off. SALF 1.0.0 builds its home page with a negative category, four category rows and a final Back row. SASR inserts a value row before Back for both drawing and input. Left, right or confirm toggle the setting. Leaving the menu saves it independently of the graphics presets.

`-DebugConsole` enables the feed and FPS display for one launch. Direct VCS launches (`-AutoVCS` or `-stories-auto`), LCS test launches and `-ConsoleTest` enable the feed even without the debug launcher. These launch options do not change the saved preference. Disabling debug mode closes quick input and F10, stops active trainer controls and clears breakpoints. It leaves script diagnostics and file logging active.

Run the settings probe in an isolated sandbox with `-stories-probe -stories-background-test -stories-menu-test -stories-trace-only -stories-settings-test`. Start with DebugMode off and no debug launch override. The probe changes the actual pause menu setting once per run. Repeat to check persistence and restore the starting value. Check `TEST debug initial` and `TEST debug final` in each session's `host.log` and require `pass=1`. Frames 660006–660010 show the initial game, the selected row before and after switching, the resumed game and the F10 result. Keep each run's frames separate.

Use `feed on` to show new messages during gameplay. Use `feed off` to clear the feed and hide subsequent automatic messages. This choice survives title switches until the process exits. T shows the current session's recent SCM actions, warnings, errors and command responses even after live lines fade. It retains up to 128 entries. Page Up and Page Down browse earlier messages. Closing T returns to the live display. F10 retains the Console and SCM Opcodes tabs.

| Command | Effect |
| --- | --- |
| `kill enemy` | Request native death tasks for current mission enemies once. Use either F10 or T. |
| `kill` | Kill the player, including while protected. Other targets besides `enemy` are rejected. |
| `vn fern`, `car infernus`, `vid 270` | Spawn the installed Infernus in VCS. |
| `god`, `god on`, `god off` | Toggle or set protection for the player and the vehicle they drive. Leaving a vehicle removes its debug protection. Aliases include `godmode` and `godemode`. |
| `heal`, `armor`, `fix` | Restore the current health or armour maximum, or repair the vehicle being driven. |
| `wanted 0` through `wanted 6` | Set stars. Zero clears pursuit. Five or six stars can raise the cap until pursuit ends or the script sets a new limit. |
| `time 18`, `time 18 30` | Set the running 24-hour clock. Omitted minutes default to zero. |
| `wea 2`, `wea rainy` | Change weather once and resume the normal cycle. Use Tab for names. VCS accepts IDs 0–7 and LCS accepts 0–4. VCS also supports `weather 0` through `weather 7` to force weather and `weather -1` to release it. |
| `fly` | Toggle on-foot flight. W/S move along the horizontal camera direction, A/D strafe, E rises and Q descends. Hold left Shift for 4× speed or left Alt for ¼ speed. Flight eases into turns and brakes on release. Movement runs before the camera update. Typing or losing focus stops movement immediately. Toggle off near the ground to avoid falling. Numpad 0 retains its SA binding. |
| `op 028E` | Inspect a command by ID. |
| `watch GET_PAD_STATE` | Count matching live calls by script thread name. Hex IDs work too. |
| `live` | Stop watching and reset the opcode table filter. |
| `feed on` | Show module warnings, errors, script diagnostics and confirmed element creation. |
| `feed off` | Hide automatic messages and stop watching. |
| `clear` | Clear console history on screen and the quick feed when entered from T. |

The feed shows up to ten lines within 34% of the screen height. Warnings are orange, errors red and successful
element creation green. Repeated messages update their count in place, including interleaved messages.
SCM summaries cover entity creation and deletion, explosions, health writes, observed deaths and mission events.
The first hit appears immediately. A burst updates the count and latest parameters in the same row at most
twice a second. For example, writes to several characters and vehicles share one health row. The last
target and requested value appear together. The engine can clamp that value. A failed creation has
its own warning. Repeated death checks count once until the script observes the target alive again.
A stale reference alone cannot establish a death. Ordinary queries, waits and jumps stay in F10 or an
explicit `watch`. Automatic summaries yield space to manual replies, diagnostics and watches.

Continuous calls keep their row active. After the last call, the line holds for eight seconds and fades
for two. A later burst starts at one. F10 and F8 retain full opcode counts. Press T to show the pointer.
Hover a summary to see its event number and click to inspect the displayed invocation in F10 while
execution continues. Click **Send** or press Enter to submit a command in either T or F10.

- Press Page Up or Page Down to recall the last 128 messages. Faded history returns over 180 ms. A full page scrolls over 640 ms along a cubic Bézier curve. Repeated taps extend the animation in proportion to the distance left. Changing direction starts at the current position. New messages do not move the page you are reading.
- Press End with the input closed, page down past the newest page, or wait ten seconds to return to live messages.
- In T or F10, each Up or Down press moves one command. Down past the newest command restores the draft.
- The debug launcher shows player X, Y and Z at the top left and FPS, Wea (weather ID) and Int (interior ID) at the top right. Use `fps off` or `fps on` for both groups. The counter samples presented frames every half second. Each glyph has seven rows with a maximum height of 28 pixels. FPS and feed preferences persist across title changes. Each new session starts with fresh input, messages and opcode counters.

### Logging from a module

Include `Debug/DebugLog.h` and use `CDebugLog::Warning(message)`, `CDebugLog::Error(message)` or
`CDebugLog::Created(element)` for direct display. The queue accepts messages from worker threads.
Only the render thread touches the feed. Use stable text for repeat counts. Keep per-instance details
such as handles in the file log. The host logger and the runtime stream already forward tagged
`WARNING` and `ERROR` lines. Choose one route per event. The script observer supplies opcode diagnostics
and verified creation events. Closing the VCS session clears pending messages.

Run `./run.ps1 -ConsoleTest -DebugConsole -BackgroundTest` and wait for `UI_TEST end` in
`build/runtime.log`. Run `python -B -m tools.Validation.check_console` to verify routing, repeat
counts, history, expiry, F10, forward placement, native help text and trainer state changes. The probe
submits test warnings and an error, uses disposable actors, and ends by testing `kill` with protection on.
This is an assisted console test.

## Command lookup

The development build reads the Sanny Builder `vcs_ps2` mode and the common definitions inherited from `vcs_psp`. The JSON library supplies explicit command names. Other names come from the INI mnemonic. Operator expressions use typed names and opcode IDs. Shared mnemonics use their subcommand or ID for disambiguation.

`ninja install` refreshes `data/opcodes.txt` and `data/opcode_aliases.txt` in the sandbox pack. The VCS package uses these files to override the built-in command names and aliases. Both titles use the active VM command catalog. For example, `op CREATE_PLAYER` resolves to `0028` in VCS and `0053` in LCS. F10 accepts a hexadecimal opcode, a command name in either case or a C++ name with the `COMMAND_` prefix. Negation keeps the base command identity. F8 exports the active game’s names and counts.

- `op SET_RADIO_CHANNEL` and `op 028E` inspect the same command.
- `watch GET_PAD_STATE` filters the live table. Enter `live` to reset it.
- `warning ADD_ONE_OFF_SOUND` lists matching warnings.
- `op 8474` shows the Sanny label and the PS2 runtime alias. See [pager behavior](pager.md).

## Animation association audit

Run `python -B -m tools.Assets.cast --refresh-lab-poses` with the lab closed to refresh the script bank in an existing sandbox. Use a clean roster build for changes to pedestrian models and their IDE file. The converter reads the counts, group ranges, names, action IDs and flags from the US disc's GAME.DTZ. Keep the original disc and MAIN.SCM unchanged.

1. Start the campaign lab with `./run.ps1 -CampaignResume -BackgroundTest -DebugConsole`. Use a prepared lab checkpoint.
2. Once in VCS, send `'animstyles' | Set-Content build/campaign.in -Encoding ascii` from the project root. Wait for `TEST animation styles=` with `written=1`. Capture again after changing the game executable, animation definitions or SALF plugins.
3. Run `ninja verify-ifp audit-animations`. The first target rebuilds the converted motions and compares their bytes with the active pack. The second checks the source catalog, installed animation names, PEDS.IDE dependencies and script references against the host snapshot.

The reports in `build/progress` separate conversion from playback.

| File | Contents |
|---|---|
| AnimationGroups.csv | Source group and IFP names, native movement binding, residency at capture time and literal play count |
| AnimationBindings.csv | Every source association, action number, flags, unique converted name and reuse count |
| AnimationHost.csv | Live SA descriptor slots, including SALF additions |
| AnimationCalls.csv | Variable animation operands and movement changes that need a runtime check |

VCSPC's `AnimMgr.h` describes the host style layout. Its `AnimationStylesPatching()` extends the built-in definitions for one-handed player movement. The numeric slots depend on the active host. The VCS adapter reads the installed table through SA's group name accessor and matches both style and IFP. A group missing from the native movement table can still supply a script clip through `0414` or `04B4`. It cannot be assigned to a ped by `015F` until a compatible movement group exists. Never substitute an unrelated numeric slot.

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
