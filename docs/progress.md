# SALF.STORIES VCS progress

All scores and mission evidence in this workbook apply to VCS. [LCS verification reports](stories.md) stay separate under `build/reports/lcs`.

Run `ninja progress` in the project root after each change and after a test session. Close the generated workbook before refreshing if Excel has locked it. The target links the lab binaries as needed, scans the original US script, checks the existing sandbox pack, runs the offline slot tests and refreshes the workbook. It never installs the plugin or starts or stops the game. Run the normal test matrix separately.

The target expects the prepared lab (`build/disc`, `build/roster`, `build/sandbox/update/gtavcs`), Python and the installed Codex Node runtime. Set `SALF_PROGRESS_NODE` to the directory containing `bin/node.exe` and `node_modules/@oai/artifact-tool` to override discovery. No packages are downloaded. A temporary module junction is removed after export.

## Files under build/progress

- `SALF-STORIES-Progress.xlsx` contains a dashboard, eight detail sheets and change history. Filters and a frozen header are provided on detail sheets. The workbook is regenerated. Use the separate opcode audit workbook for its existing status and ownership fields.
- `current.json` contains the full inventory, measurements, current version string and retest queue. The dashboard percentage is an evidence score. It does not estimate hours left.
- `history.jsonl` keeps one compact snapshot per change in measured state, including build transitions and additional passes on the same build. Identical repeats keep the previous timestamp. Each row records module scores, mission stages, all-time best results and current evidence. The first row is the first measurement. Earlier evidence is included without inventing dated snapshots.
- `runs/*.json` holds compact summaries per tested version. The launcher captures a tagged session before log rotation. Capture errors produce a warning and allow the game to launch. No screenshots or full traces are copied here.
- `reviews.json` is optional manual evidence. Keep this directory when cleaning the build. Back it up before deleting the workspace. A corrupt journal or an export error stops publication. Concurrent refreshes are excluded by the Windows file lock.

## Evidence rules

A version is the lowercase SHA-256 of `build/SALF.STORIES.asi`, a colon and the SHA-256 of the complete original MAIN.SCM. The game logs the loaded plugin and script hashes. Both must match for current credit. The display plugin, external settings, mods and individual converted assets are outside this identity. The dashboard measures the linked build even when another build is installed. File checks measure the sandbox as it exists at refresh time.

The collector reads runtime.log, previous.log and captured summaries. It rechecks the archived strict route against the original script and the log digests in strict-phil/route-report.json. Legacy sessions and preview reports without build identity contribute only to historical results. The archived runs used assistance including travel, boarding, aiming and cutscene skips. Separate checkpoint sessions contribute unique passes only. Fresh run is the maximum number of verified registrations in a single new-game strict session. The dedicated campaign tests retain their own route and order checks.

Strict verification requires an original resident digest, segment offsets and digests, completion calls, matching registrations, correct rewards when requested, mission music, progress and cleanup. Errors, missing commands, direct mission previews, duplicate registrations and mixed sessions invalidate a pass. A natural scene ending requires the expected final frame, area, animation coverage, audio end and captions. A skip is recorded separately. Reaching a natural ending does not certify visual fidelity.

Blockers count distinct recorded stop messages and failed offline checks. A run contributes its first stop. Stops stay visible for that build. Static FATAL gaps are risks even if the command has never run. A retest means the highest prior stage lacks equivalent evidence on this build. A coverage drop compares two successive measurements. A zero blocker count gives no assurance about untested content.

## Scoring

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

## Manual evidence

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
