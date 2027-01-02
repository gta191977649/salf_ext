# San Andreas Stories Runtime manual saves

Load Game and Delete Game display five indicators in SALF order (SA, III, VC, VCS, LCS). Select the fourth or fifth dot to open a Stories title. Each title has eight manual slots. The native SALF storage selector still receives IDs 0 through 2. The native Autosave row remains visible.

Launch `Start-Stories.cmd` and select Vice City Stories. After completing *Soldier*, walk to the disk icon in the barracks. Select a slot with Up or Down, press Enter, and choose Yes. Cancelling returns to the list. Press Esc there to resume play. A successful VCS save advances the clock by six hours.

LCS uses the original SLUS-21423 resident save script. At a safehouse, walk into the disk on foot between missions. Opcode `03DD` opens SALF page 16. The script polls `03DE` until the dialog closes. A successful write advances game time by six hours. The LCS profile persists 541 original script variables. Loading restores the interior, player state and clock, and reconstructs the 18 garage handles from the original declarations. Transient mission threads are excluded.

## Files and compatibility

Manual multi-instance windows resolve each Load Game slot in order from their own `userfiles` directory, the title's primary `vcs-play\userfiles` or `lcs-play\userfiles` directory, then `build\sandbox\userfiles`. A local file always takes precedence. The menu labels fallback slots `[Shared]`. Saving and deleting affect only the current window's local files. Automated multi-instance probes use separate `vcs-test` or `lcs-test` profiles without this fallback.

- VCS uses `build\sandbox\userfiles\GTAVCSsf1.b` through `GTAVCSsf8.b`. LCS uses `GTALCSsf1.b` through `GTALCSsf8.b` in the same directory. SA, III and VC keep their original files.
- SASR retains the `SALF.STORIES/1` file signature for compatibility. The header identifies the game, US release, full script SHA-256 and payload length. The payload includes source weapon IDs, ammunition, clip counts and persistent variables. The final SHA-256 covers the header and payload. Loading rejects other titles, legacy `SALF.VCS` files, mismatched script digests and malformed data.
- The writer creates a temporary file in the same directory, flushes it, reads it back, and verifies it before replacement. It refuses to overwrite or delete invalid saves, hard links, and reparse points. Back up a corrupt file before moving it out of the slot directory.
- The sandbox requires SALF 1.0.0 or 1.1.0 with `SavePages = 1`. The native menu draws slots, dates, cursor, confirmations, and results. The extension supplies Stories slot state, mission names, and dates while drawing, then restores the original buffers.

### VCS activity records

The VCS writer adds the optional `ACT1` block before the SCM variable count when the player has an activity record, a changed health or armour limit, or a nonzero kill counter. The tag exceeds every valid SCM variable count. Earlier saves with the same signature still load with empty records and limits of 100. Older builds cannot load a slot containing `ACT1`. LCS keeps its separate transport block.

`044D` records completed activity coordinates in three groups of up to 100 XY points. VCS stores nonempty groups in an optional `BLP1` block after any `ACT1` data and before the SCM variable count. Existing saves without the block start with empty groups. A save containing `BLP1` requires a reader that supports it. On the native pause map, press `1` for unique jumps, `2` for rampages or `3` for balloons. Press the selected key again to hide the group. The selection lasts for the current session. Restart penalties and pending weapon returns are also session state.

The records include service levels and totals, six empire job counters, stunt distances, scores, finishing positions and course times. The game restores the limits before applying current health and armour. The resident script remains responsible for unlocking and applying other rewards.

VCS stores nonzero Empire development and repair spending in an optional `EMP1` block after any `ACT1` and `BLP1` blocks, before the SCM variable count. Both totals default to zero in earlier saves. Older builds cannot read saves containing `EMP1`. Site ownership and mission progress remain under SCM control.

VCS `036A` invokes SA `0595` to count a completed odd job, transfer pending kills to the legitimate total and update the mission timestamp. It leaves the last story key intact. Both VCS `036A` and `01EB` cancel a pending restart override through SA `01F6`. After restoring the story key, loading restores both kill counters separately, following the two fields saved by SLUS-21590 at `0x28F1B8` and `0x28F1D4`. The `ODDJOB passed` trace records a script request. It does not certify a strict mission pass.

### LCS activity records

LCS writes the optional `LCA1` block after the ferry and import blocks, before the SCM variable count. It stores service totals, best levels, health and armour limits, delivery counts, sales, scores and race records. Taxi fares and earnings stay in the existing driving record. The loader accepts earlier slots without `LCA1` and restores the limits before applying health and armour. Older releases cannot read slots containing `LCA1`. The VCS `ACT1` layout is unchanged.

## Script and engine integration

| File | Responsibility |
|---|---|
| `src/Scripts/CommandsWorld.cpp` | Resolve `PICKUPSAVE` for `013F`, `0140`, and `0141`. The original `SAFEHOU` thread requests the menu with `0260` and waits for completion or cancellation with `0261`. |
| `src/SaveGame/PcSave.cpp` | Use the selected MAIN.SCM variable table to store persistent variables alongside the script digest, player data, and checksum. |
| `src/Core/Game.cpp` | Restore variables before MAIN runs. The original script selects `INITSAV` and recreates threads and objects without serializing host pointers. |
| `src/SaveGame/GameStorage.cpp` | Restore the player, weapons, statistics, time, weather, interior, and entrances after the script returns control. |
| `src/Frontend/SavePages.cpp` | Handle Stories confirmation separately on SALF pages 9 (load), 10 (delete), and 16 (save). The extra title ID stays outside SA's save path. |

## Regression tests

Run `.\run.ps1 -Test -NoLaunch` for format and slot isolation checks. For live tests, run `.\run.ps1 -SaveTest <mode>` once per row in order. Close the previous test window before launching the next session. Reserve `build\save-regression\GTAVCSsf8.b` for these tests.

| Mode | Expected behavior |
|---|---|
| `store` | Start a new game, complete *Soldier* with travel assistance, approach the disk, and confirm slot eight. |
| `resume-cycle` | Load from the menu, check the explicit and unbound grenade variants, change equipment and weather, and overwrite the slot at the disk. |
| `resume-cancel` | Reload, check player state, cancel a save, verify the unchanged digest, and leave the barracks. |
| `delete` | Confirm deletion on the native page and check that slot eight is gone. |

Run `python -B -m tools.Validation.check_saves <mode>` after each session, before starting the next. For a byte comparison, copy the test save to `build/before-cancel.b` before `resume-cancel` and run `python -B -m tools.Validation.check_saves resume-cancel --before build/before-cancel.b` afterwards.

Inspect `SAVE`, `CONTROL`, `ENEX`, and `GROUND` in `build/runtime.log` and `SLOTS` in `build/sandbox/host.log`. This sequence covers the barracks save point after the first mission.

## LCS foreground checks

Use a separate test session for each command. The probe uses `build\lcs-save-regression\GTALCSsf8.b`. The store and resume-cycle modes overwrite that test slot. Leave `STORIES_LCS_TEST` unset for manual play.

```powershell
$env:STORIES_LCS_TEST = '1'
.\run.ps1 -LcsStoryTest -Probe -SaveTest store
.\run.ps1 -LcsStoryTest -Probe -SaveTest resume
.\run.ps1 -LcsStoryTest -Probe -SaveTest resume-cycle
```

The first run requires a completed mission and a visit to a safehouse. The second loads the slot through SALF page 9. The third also enables a new save after the script registers another mission and the player returns to the disk. Compare `SAVE capture`, `SAVE finished committed=1`, `SAVE restored` and `SAVE verify` in `build/lcs-runtime.log` across launches. Archive the log before restarting. Allow for elapsed game minutes during verification.

When travel assistance is enabled, the test driver accepts a single line of space-separated coordinates in `build/lcs-travel.txt` with an optional vehicle heading in degrees. A live vehicle handle in `build/lcs-vehicle.txt` requests the driver seat. Use `-1` to leave. For GUI input during a script control lock, put a pad index and duration in milliseconds in `build/lcs-button.txt`. A live opponent handle in `build/lcs-opponent.txt` selects the SA combat driver. Use `-1` to stop targeting. These files are consumed by the foreground probe. Classify runs using these inputs as assisted. Confirm completion with the script's registration, progress change and cleanup in the log.
