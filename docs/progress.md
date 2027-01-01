# San Andreas Stories Runtime progress

VCS and [LCS](#lcs-progress) have separate workbooks, journals and mission evidence. `Run-Progress.cmd` refreshes and opens both available workbooks. Use `Run-Progress.cmd --no-open` or `ninja progress` to refresh without launching a viewer.

Run `ninja progress` in the project root after each change and after a test session. Close the generated workbook before refreshing if Excel has locked it. The target links the lab binaries as needed, scans the original US script, checks the existing sandbox pack, runs the offline slot tests and refreshes the workbook. It never installs the plugin or starts or stops the game. Run the normal test matrix separately.

The target expects the prepared lab (`build/disc`, `build/roster`, `build/sandbox/update/gtavcs`), Python and the installed Codex Node runtime. Set `SASR_PROGRESS_NODE` to the directory containing `bin/node.exe` and `node_modules/@oai/artifact-tool` to override discovery. No packages are downloaded. A temporary module junction is removed after export.

## Implemented missions

Dashboard shows **Implemented by opcode** for VCS story missions, VCS side activity segments and LCS registration keys. Filter **Implemented** in Missions or Side Missions to see the individual results. Each mission counts once when every distinct opcode in its original segment and reachable shared routines has a VM or HOST binding. The scan follows constant resident targets, nested calls and conditional branches. It excludes unrelated resident code and independently launched background workers.

Direct gaps count unbound IDs in the segment. Shared gaps count additional unbound IDs in reachable resident code. Missing opcodes lists the IDs once each. An UNKNOWN or MISSING route prevents implementation credit. History leaves earlier measurements blank when this metric was unavailable.

This static check does not verify handler behavior, assets or mission completion. Strict passes still require gameplay evidence. The existing VCS weights and review stages remain unchanged.

## LCS progress

The optional LCS input is the original US PS2 SLUS-21423 script in `build/disc/lcs/main.scm` or `build/sandbox/update/gtalcs/data/main.scm`. Every available copy must match the release hash. If neither file exists, only VCS refreshes and any earlier LCS workbook is stale. See [Preparing scripts](stories.md#preparing-scripts) for the developer fixture. The two reports publish independently. If a refresh fails, check which workbook was updated before using it.

### Files under build/progress/lcs

- `SASR-LCS-Progress.xlsx` opens on Dashboard. Missions lists registration keys. Segments includes the resident program and every original table entry. Opcodes lists distinct IDs used by the script. Sessions links the observations to logs by filename and SHA-256. Regressions separates lost bindings, runtime stops and pending retests. History keeps the ASI and script identities for each measured change.
- `current.json` stores the inventory, session classifications and observations. `history.jsonl` stores versioned snapshots. Repeating a refresh with unchanged measurements preserves the earlier timestamp.
- `runs/<SHA-256>.log` preserves complete gameplay traces with a registration or runtime stop. The launcher uses `python -B -m tools.Validation.progress_lcs_evidence` before rotating logs. The same command can preserve a finished session manually. Keep the archives with the journal. A checksum mismatch stops the LCS refresh.

### LCS inventory

The Opcodes sheet reports scope separately from the VM or HOST route. The resident gap count includes every unbound ID, including multiplayer-only and debug commands. The dashboard and JSON also separate single-player gaps. See [resident activity validation](lcs-validation.md#resident-activities) for the retail branch checks and live test procedure.

The collector reads the eight-byte-prefixed image and follows its original table. The 118 segments include initialization, activities and helpers. The mission denominator is the 70 distinct `031D REGISTER_MISSION_PASSED` keys found in those segments. This count does not establish full game completion. Activities without a registration key have only structural coverage.

The offline scan starts at the resident `MAIN` entry after the three header jumps. It uses the LCS definitions from the same Sanny Builder mode as the compiler, including fixed eight-byte names, thread lists and CALL headers. SLUS-21423 dispatch entries at `0x3A662C` and `0x3A6630` share the zero-operand return at `0x10FEF0`. The scanner recognizes the lengths of `00C3` and `00C4` and leaves both unbound. An unknown length or segment overrun stops publication.

`scm.exe --title lcs catalog` supplies the VM, HOST, UNKNOWN and MISSING routes. A static catalogue entry can have a measurable length while the VM still rejects it. Direct gaps cover only the instructions stored in that segment. The Missions sheet also checks shared routines. Segments retains the direct inventory for each segment and the full resident program. Static gaps never count as live stops or proof of execution. VCS policy severities and module weights do not apply to this report.

### LCS gameplay evidence

The collector reads the archives and `build/*lcs*.log`. Capture and refresh check `build/lcs-runtime.log`, `build/sandbox/drive/lcs-runtime.log` and `build/sandbox/play/lcs-runtime.log` independently. Windows skips a log while a writer has it open. Refresh again after the session closes. Identical files count once. Each trace requires exactly one matching `BUILD` line, `PACK LCS5 strict` and strict resident digest. The [frontend checks](stories.md#checking-the-sandbox) in `build/reports/lcs` do not enter gameplay totals. Current results require the linked ASI and the complete original script hashes. Earlier verified keys remain in History. Current results are recalculated from available raw logs every time.

A qualifying trace must show the original resident `041C` launch for the exact segment, verified segment ranges and digests, mission start, a conditional branch, the original `031D` site and matching host key, `0311` progress, `00DD` cleanup and termination. Reward and tune commands require matching native effects where present. Cleanup and progress may precede registration or follow it. Preview starts, forced debug commands, duplicates, mixed sessions and later faults invalidate the session. Failed attempts are eligible only for the dedicated retry check. Sessions lists the first stop separately from incomplete evidence.

Strict totals exclude automation markers, test actions, console input and logged scene skips. Assisted totals count independently by key. A missing assistance marker cannot rule out external intervention. Fresh now counts the longest qualifying strict sequence in one new game. A restored checkpoint can supply individual keys only. A retest means the best prior completion or a verified retry is absent from the current build. A lost binding compares adjacent measurements. An empty stop list says nothing about untested paths.

### LCS controller runs and failure retries

**Input-only** requires `PAD_RUN begin mode=normal`, a `PAD_SAMPLE` record and the same original script and native completion evidence. The collector checks the controller observer's `PAD_EVENT` addresses and owners against the original segment. `PAD_CLEAN` must report zero remaining resources for that owner after each `00DD`. Assistance and console actions disqualify Input-only runs. These results do not enter Strict or Assisted. A key can appear in more than one category through independent runs. The Missions sheet shows the strongest completion in the order Strict, Input-only and Assisted.

All controller modes require an input sample and allow a cutscene skip only when `PAD_SKIP key=SPACE source=ProcessKey` precedes the skip in the same scene. Direct test hooks and unmarked skips invalidate the run. Sessions lists native SPACE skips. Controller tests do not verify full cutscene playback. A drive log without controller markers cannot earn completion credit and is excluded from the digest archive unless it records a runtime stop.

The `current` and `ever` fields of each LCS snapshot record distinct `input_only` keys. `input_checkpoint` is the subset recorded after a verified `SAVE restored` marker. `input_consecutive` is the longest sequence of distinct registrations from one new game in normal controller mode. The collector never joins separate sessions. Earlier journal rows without these measurements have blank cells in History.

**Retry verified** requires `PAD_RUN begin mode=failure`, an original `031C` start, a failure branch, `00BA` with the original `M_FAIL` operand and the native failure message. The failed owner must release resources, reach `004E` and be replaced by a different owner starting at the same `031C`. The retry needs a fresh conditional branch and a successful completion in the same log. The VM may omit instruction traces for previously visited sites. The observer supplies the repeated start, cleanup and termination sites. Registration, reward, progress and tune evidence must belong to the successful attempt. Sessions reports owner IDs and failure and cleanup addresses. The `retries` set counts each proven key once, independently of all completion totals. One verified loss and retry covers only that path.

**Assisted approaches** move a pedestrian or vehicle near a target before applying controller input. `PAD_RUN begin mode=approach` uses the normal completion checks. `PAD_RUN begin mode=approach-failure` uses the failure and retry checks. Both require exactly one `ASSIST approach enabled` after the mode declaration and before the first controller sample, mission event, move or skip. Each recorded move must identify a `vehicle` or `ped` with a nonnegative integer ID and finite three-coordinate `pos` and `goal` values. Other assistance and console actions invalidate the run except for the two hazards below.

Only `approach-failure` allows a single `water` or `fall` event within the failed attempt. An immersion identifies the vehicle or companion. A fall places the player above their current position and lets SA simulate the impact. The collector requires a native `DEATH_ARREST` record with cause `death`, followed by the original `0117` at the recorded resume address in the same mission before the failure message.

An unscheduled player death in a monitored `approach` run has a separate recovery check. One mission must fail and then register under a different owner in the same process. Both owners must clean up and exit. Require exactly one native death, its matching `0117`, no staged hazard and all success effects in the second attempt. The workbook records an assisted retry. The ordinary Drive completion check rejects this outcome. Use `--recovery` with the offline verifier to require it explicitly.

Sessions shows the observed condition and its script address under **Observed condition** and **Check IP**. For immersion, the recorded entity and owner must match the failed attempt. The original query must be `02C4` for `in_water` or `011D` for `dead`, including negated forms. A player death shows `player death` and its `0117` resume address. Older runs without a condition observation retain empty fields. A failure message alone cannot establish its cause.

An `approach-failure` session may complete earlier missions before the targeted loss. Each earlier key requires its own original launch, distinct owner, complete success evidence, cleanup and termination in order. Every recorded immersion in a multi-mission retry must occur during the failed attempt before its failure message. Exactly one failed attempt and a successful retry of that same mission must finish the sequence. Missing or conflicting evidence invalidates the whole sequence. Controller-only `failure` sessions still require a single mission.

Both approach modes credit only Assisted completions. All verified keys in the sequence enter Assisted. Only the final retried key enters the `assisted_retries` subset shown in Missions, Dashboard and History. Sessions lists that key separately from the logged keys, alongside both owners. Neither approach mode contributes to Strict, Input-only, their fresh sequences or controller-only `retries`.

Run `python -B -m unittest discover -s tests -p "test_progress*.py" -v` to exercise the collectors, archive checks and title isolation.

## VCS files under build/progress

- `SASR-Progress.xlsx` contains a dashboard, eight detail sheets and change history. Filters and a frozen header are provided on detail sheets. The workbook is regenerated. Use the separate opcode audit workbook for its existing status and ownership fields.
- `current.json` contains the full inventory, measurements, current version string and retest queue. The dashboard percentage is an evidence score. It does not estimate hours left.
- `history.jsonl` keeps one compact snapshot per change in measured state, including build transitions and additional passes on the same build. Identical repeats keep the previous timestamp. Each row records module scores, mission stages, all-time best results and current evidence. The first row is the first measurement. Earlier evidence is included without inventing dated snapshots.
- `runs/*.json` holds compact summaries per tested version. The launcher captures a tagged session before log rotation. Capture errors produce a warning and allow the game to launch. No screenshots or full traces are copied here.
- `reviews.json` is optional manual evidence. Keep this directory when cleaning the build. Back it up before deleting the workspace. A corrupt journal or an export error stops publication. Concurrent refreshes are excluded by the Windows file lock.

## VCS evidence rules

A version is the lowercase SHA-256 of `build/SASR.asi`, a colon and the SHA-256 of the complete original MAIN.SCM. The game logs the loaded plugin and script hashes. Both must match for current credit. External settings, mods and individual converted assets are outside this identity. The dashboard measures the linked build even when another build is installed. File checks measure the sandbox as it exists at refresh time.

The collector reads runtime.log, previous.log and captured summaries. It rechecks the archived strict route against the original script and the log digests in strict-phil/route-report.json. Legacy sessions and preview reports without build identity contribute only to historical results. The archived runs used assistance including travel, boarding, aiming and cutscene skips. Separate checkpoint sessions contribute unique passes only. Fresh run is the maximum number of verified registrations in a single new-game strict session. The dedicated campaign tests retain their own route and order checks.

Strict verification requires an original resident digest, segment offsets and digests, completion calls, matching registrations, correct rewards when requested, mission music, progress and cleanup. Errors, missing commands, direct mission previews, duplicate registrations and mixed sessions invalidate a pass. A natural scene ending requires the expected final frame, area, animation coverage, audio end and captions. A skip is recorded separately. Reaching a natural ending does not certify visual fidelity.

Blockers count distinct recorded stop messages and failed offline checks. A run contributes its first stop. Stops stay visible for that build. Static FATAL gaps are risks even if the command has never run. A retest means the highest prior stage lacks equivalent evidence on this build. A coverage drop compares two successive measurements. A zero blocker count gives no assurance about untested content.

## VCS scoring

The dashboard sums weight times score. Editing a weight in Excel recalculates that copy only. The durable weights are in `tools/Validation/progress.py`. The module peak starts with the first snapshot. The mission Best column also includes older validated strict runs.

| Module | Weight | Measurement |
| --- | ---: | --- |
| Story Missions | 30% | Mean stage of 59 distinct PS2 completion IDs |
| SCM Engine | 15% | Distinct VM or host bindings divided by distinct used opcodes |
| World & Map | 12% | Presence of 14 world, room, zone, radar and water files |
| Vehicles | 8% | Source roster with SA slot, IDE entry and DFF/TXD in the IMG |
| Characters & Animation | 8% | Mean of ped pairs, weapon pairs and ped animation file presence |
| Side Missions & Empire | 7% | Mean stage of 35 remaining activity and helper segments, including unclassified entries |
| Cutscenes | 6% | Half archive triplets and half current natural endings |
| Audio | 5% | Mean of radio streams, wave files, index, frontend effects and mission tune checks |
| Save & Load | 4% | Offline slot, corruption and isolation tests |
| Graphics & Weather | 3% | Weather and timecycle receipt sizes |
| SALF Integration | 2% | Installed core check including all 101 segments |

Outside the two mission groups and cutscenes, automated checks earn half of the measured ratio until a matching manual runtime signoff unlocks the remaining half. This conservative cap separates structural coverage from in-game behavior. A handler may cover only some variants. A file pair does not prove correct physics, skeletons or rendering. The roster denominator retains unassigned source IDs.

| Points | Mission stage | Evidence |
| ---: | --- | --- |
| 0 | Not Started | No decoded inventory |
| 10 | Decoded | Original instructions scanned |
| 25 | Opcodes Ready | Direct and reachable constant-target shared calls have bindings |
| 40 | Assets Ready | Reviewed mission-specific dependencies |
| 55 | Playable | Reviewed reachability of player control |
| 75 | Strict Passed | Current strict proof, including assisted runs |
| 90 | Regression Passed | Strict proof plus unassisted repeat, retry and save/load checks |
| 100 | Verified | Prior checks plus unassisted fidelity review |

The scan excludes the resident block and initialization segments 0–6 from activity scoring. Shared traversal follows fixed targets and conditional fallthrough. Independently scheduled workers and dynamic targets can still fail in play. Opcode story impact counts affected story IDs once each.

## VCS manual evidence

Use the exact `snapshot.version` from current.json as the top-level key in reviews.json. Use a mission ID, a side segment key such as `SEG_14`, or an eligible module name inside it. Supply a real trace or review reference. For example, the shape for a player-control review is

```json
{
  "<ASI SHA-256>:<SCM SHA-256>": {
    "JER_A01": {
      "stage": 55,
      "evidence": "<review record with build and timestamp>",
      "assisted": true
    }
  }
}
```

Story stages at 75 and above require matching automated strict proof. Side activities lack uniform registration calls, so a reviewer must document their completion. Stages above 75 and module signoffs require `assisted` set to false. A module signoff uses stage 100. Review text is an attestation, not a machine verification of the linked material. Rerun `ninja progress` and confirm the change in History and the relevant detail sheet.
