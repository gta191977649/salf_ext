# VCS story validation

Use PowerShell in the single-player lab at D:\dev\salf_ext. Build with Ninja. Run one sandbox instance at a time. The retail installations, MTA and the source ISO are outside the write targets.

## Diagnostics

- Run `.\run.ps1 -Build -MenuTest` to start a new VCS game with strict opcode handling. A missing implementation and an unknown signature stop at the original instruction address. Inspect the paused frame with F10. The report in build\assertion.txt includes the most recent 32 instruction records. Closing the assertion panel leaves simulation suspended.
- Add -Exploration only for debugging. The log header marks this mode. Unsupported commands are reported and can change the observed control flow. A registration or reward in this mode cannot certify story progression.
- Add -BackgroundTest to run on an isolated, unshown Windows desktop. The lab mixer receives zero gain. VCS still opens the audio device and advances the streams, sending silence. This verifies resource selection, decoding, submission and completion. It cannot verify listening quality or perceived synchronization.
- The sandbox normally skips the startup logos. Use -ShowLogos to retain them. Avoid combining the scene preview with a mission or save test.

## Scripted tests

~~~powershell
ninja -j8 all headers
ninja test
ninja -t missingdeps all headers
.\run.ps1 -Build -MenuTest -StoryTest -BackgroundTest
# Once both mission tunes finish, verify the log from this run.
python -B -m tools.Validation.story --require-first-two
~~~

StoryTest uses the existing Soldier travel and vehicle assistance. It follows the contact point published by the script after the barracks exit. In the next mission it requests a normal cutscene skip after three seconds, enters the marked vehicle and travels to coordinate blips when control returns. The driver follows live enemy blips and assigns native SA shooting and melee tasks to the player. Between missions, the driver visits the nearest pistol pickup published by INITPU and logs the actual inventory before approaching the next contact. SA resolves hits, damage, pickups and death. No test command grants weapons, armour or health. Passenger entry remains under game control. It captures the first marked enemies after control returns. It does not write the script's globals, start a particular segment or advance the instruction pointer. Run MapTest separately. MapTest requests the SA pause map after the barracks exit. The lab captures BMP frames under build\sandbox\probe. The test must be stopped before starting another run.

### Failure paths and retry evidence

~~~powershell
ninja all headers test test-stories
python -B -m tools.Validation.check_failures
.\run.ps1 -Build -FailureTest -BackgroundTest
# After the retry, preserve the log before launching a separate test.
Copy-Item build/runtime.log build/failure-audit/death.log
python -B -m tools.Validation.check_failures --log build/failure-audit/death.log
~~~

The inventory checks the original US script digest and instruction addresses. It includes the resident program, seven initialization segments, 59 story segments and 35 side or helper segments. The unit tests execute each original `009C` switch and each `009D` comparison with both interrupt states, including negated forms. They also exercise the outer call, nested unwind and original branch for every matching mission entry. The VM tests do not run the SA world.

`build/failure-audit/missions.csv` lists each segment. The actor, vehicle, object, damage and clock columns count potential inputs to decisions. They also include checks on unrelated routes. The reachable columns follow the interrupted fallthrough, both sides of conditional transfers, calls to local and shared routines and their possible continuations. They exclude independently launched workers. `build/failure-audit/paths.json` records instruction addresses, raw opcodes, operands, direct handler calls and possible phase transitions. The scanner prints variable references with initial values. A candidate transition can be unreachable or have other uses. Neither a reachable print nor a reachable cleanup proves that live actors, timers or physical events can trigger it.

`build/failure-audit/guards.csv` follows incoming jumps and calls to local failure handlers. Each row gives the nearest conditional along one predecessor path. `condition` is the aggregate result needed at that branch. `last_test` retains the raw opcode and `negated` identifies its NOT bit. Inspect earlier terms in a compound IF before attributing a failure to a single test. There can be several rows for one transfer. For example, in `JER_A02` the call at `0xbee08` follows a false `IS_CAR_STILL_ALIVE`, while the call at `0xbee2e` follows a false `IS_CHAR_STILL_ALIVE`. Phase-based handlers require following the candidate writes in `paths.json` back to the original decision.

`BUILDDE` has the same continuation for both values of `009D`. Segments 8 and 12 have no such entry. `SRANGE` has its own actor checks, failure print and cleanup. `QTTRIAL`, `BTRIAL`, `DTRIAL` and `GTRIAL` have separate cleanup routes that do not require the ordinary failure print on interruption.

`-FailureTest` requests a normal opening skip and creates one nearby SA explosion after control returns. `-ArmedFailureTest` also uses the travel driver until the original script gives the player a weapon. Both are assisted tests. The validator requires matching build and segment hashes, the original resume address, a true `009D`, the failure print, cleanup, termination, a native inventory penalty and a new owner at the same entry. An armed probe must capture at least one weapon. Repeat `--log` for separate runs of the same build. These tests do not exercise a purchase, an arrest or every objective-specific loss. The strict success verifier excludes the probes.

### Checking the return to Fort Baxter in Conduct Unbecoming

Use the [campaign controls](test-build.md#campaign-controls). Enable `shots on` after the club scene and before returning with Mary. Drive into the objective with Mary in the passenger seat. Leave observation enabled through the trailer shots and the completion cue. The first approach marker can lie outside the entry trigger. Follow the road into the base.

Run `python -B -m tools.Validation.check_base_return` from the project root. The checker expects the US vehicle branch. It checks movement, speech and gesture overlap, both aim commands, the walk away, and camera interpolation. Review frames beginning at `build/sandbox/probe/670000.bmp` for composition. Position and blend samples alone cannot verify the rendered pose.

For a session started from a campaign checkpoint, also run `python -B -m tools.Validation.story --require-resumed JER_A03`. This separately checks the original segment and completion sequence. Record travel, boarding, and combat assistance when reporting results.

### Interpreting the first two missions

The US disc stores Soldier as segment 7 and Cleaning House as segment 44. They share a resident routine that issues 01EB. Check for both the script call and a matching host key. A message on the HUD alone does not establish completion. The validator reads the offsets from the eight-byte-prefixed SCM and verifies SHA-256 over each loaded range.

| Evidence | Meaning |
| --- | --- |
| 0145 and GARAGE | Each garage request has a distinct VCS handle and SA slot. INITGA requests ten garages on this disc. |
| 00E4 and 009F | Repeated attack requests should retain the active task. SA controls lethal damage, death animation and the condition read by the mission. |
| 0112 then 00E6 | Releasing mission ownership retains the reference while the ped remains in the SA pool. |
| 0482 and GESTURE | Observe the active area change, the requested clip IDs and the association result. The room must return to the exterior before the delivery. |
| 037B, SCORE and PROGRESS | Verify that SA credited the amount requested by the script and the mission advanced progress. |
| 01EB and REGISTER | The original mission script registered the mission and SA stored the same key. |
| MISSION cleanup and MISSION_TUNE complete | Mission resources were released and the selected audio buffer reached its end. |

Use the status column of opcodes.tsv to identify an unbound command. Some PS2 metadata still uses an unknown_* description for a decoded command. The observed section of the JSON counts unique logged addresses and opcodes per mission, including calls into resident code. It does not measure unvisited paths. The run covers the success route with cutscene skips, assisted travel and combat. It leaves full cinematic playback, complete save/reload coverage, independent verification of individual PS2 flag effects and later missions to separate tests.

## Cutscene sweeps

~~~powershell
.\run.ps1 -Scene JERA2 -BackgroundTest
.\run.ps1 -SceneSweep -SkipScenes -BackgroundTest
.\run.ps1 -SceneSweep -BackgroundTest
python -B -m tools.Validation.story --require-full-playback
~~~

Run these individually. Each preview parks the VM after the initial player spawn. The same scene loader and player serve previews and normal SCM playback. A sweep takes about 63 minutes of scene time plus loading. A private preview writes build/preview-<PID>.json at exit and restores the sandbox window configuration. After three minutes without new log output, the watchdog terminates only its own isolated preview. Ordinary story tests and strict assertion sessions have no watchdog timeout. Add -Probe to a single preview to save camera samples at 1, 3, 6, 10, 20, 40 and 65 seconds. A skip sweep waits for one second of animation, then requests skip and release. The report in build\story-report.json distinguishes the two. A clean natural end requires the final camera sample, the end of the voice buffer, all caption cues reached, the expected number of active skin clips and release of the cast. Visual accuracy needs a separate check.

## Data and conversion

The USA installer reads the original script, model keys, GXT, weather, HUD and empire dictionaries, radar tiles, radio, mission speech, scene archives, scene dialogue and MISCOM2 directly from the supplied disc. A complete installation works without a mounted disc. VCS command 022B with argument 1 owns the mission cue. A score change or printed message does not start it.

The development cast is still a separate conversion step. With the core installed, the local converter and reference tooling available and the test game closed, run these commands in order.

~~~powershell
python -B -m tools.Assets.story_cast
python -B -m tools.Build.story_pack
python -B -m tools.Assets.story_faces
python -B -m tools.Build.story_pack
~~~

The first pack generates the scene index used for facial sampling. The second includes validated head-space tracks and matching geometry. The original cuts archive and original map DAT stay intact. The optional story.dat mounts story.img and story.ide. Six shared animation blocks prevent exhausting SA's block table. Each animation has a scene-qualified name. The face exporter records unsupported rigs separately in build\story-cast\faces\report.json.

The 49 archive groups include 48 story scenes. INTRO declares cstester, contains an Intro_point animation and lacks a matching dialogue stream. It is parsed by the asset check and excluded from the voiced sweep. The live military convoy is directed by SCM outside the archive player.

## Interpreting coverage

The radar index contains 54 USA names. The 68-entry HUD dictionary contains 49 matching textures. The remaining names are hardware, radar_bcase, radar_mpBomb, radar_boat and radar_heli. A missing sprite uses a native generic marker with a resource diagnostic. A replacement is eligible through the VCS Mod Loader. Keep the HUD and pause legend bound to the same relocated SALF sprite array. Do not use the stock SA sprite numbers as VCS IDs.

SA looks up a weapon HUD texture by appending ICON to the host model name. The roster packer preserves the original weapon texture and adds that lookup key to 37 weapon dictionaries. Two dictionaries contain the same minigun artwork. The gestures bank contains 90 original associations, including the empire and Jerry animation groups. Run python -B -m tools.Validation.check_ifp to compare the staged animations against a fresh conversion.

The strict story gate checks the resident script digest, the original mission offset table and the segment hashes. In one strict session it requires native garage creation, both 01EB commands, ordered host registrations, mission cleanup and both completed MISCOM2 streams. The validator rejects assertions, unknown commands, resource errors and deaths. Use an archived runtime.log as the positional argument to validate older runs. The skip sweep, scene preview, save tests and exploratory travel do not establish that gate.
