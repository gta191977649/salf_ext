# Manual saves in VCS

Launch `Start-Stories.cmd` and select Vice City Stories. After completing *Soldier*, walk to the disk icon in the barracks. Select a slot with Up or Down, press Enter, and choose Yes. Cancelling returns to the list. Press Esc there to resume play. A successful save advances the clock by six hours.

Load Game and Delete Game show four indicators in SALF order (SA, III, VC, VCS). Click the fourth dot to open Vice City Stories, or use Left from SA, Right from VC, or Tab. During VCS play the list opens on VCS. Move the cursor over a slot and click to enter confirmation. Press and release over the same choice to confirm. Right-click or press Esc to cancel. The VCS save list retains the native layout and its eight manual slots. The fourth indicator is a display choice only. SALF storage still receives IDs 0 through 2.

## Files and compatibility

- Back up existing files from `build\sandbox\userfiles\GTAVCSsf1.b` through `GTAVCSsf8.b`. SA, III, and VC use their own filenames.
- This extension's format targets the US PS2 script. It does not import PS2 memory cards or SA saves. The native Autosave row remains visible, but only manual saving is supported.
- This build reads earlier saves with or without the `SAT1` statistics block. Jump records, unique jumps and taxi totals use `SAT2` when any of them is nonzero. `SAT3` also records empire attack and defence results. Older builds cannot read saves that use a newer statistics block. Keep a separate slot if you plan to switch back. The original script digest and saved variable layout are unchanged.
- The writer creates a temporary file in the same directory, flushes it, reads it back, and verifies it before replacement. It refuses to overwrite or delete invalid saves, hard links, and reparse points. Back up a corrupt file before moving it out of the slot directory.
- The sandbox requires SALF 1.0.0 with `SavePages = 1`. The native menu draws slots, dates, cursor, confirmations, and results. The extension supplies VCS slot state, mission names, and dates while drawing, then restores the original buffers.

## Script and engine integration

| File | Responsibility |
|---|---|
| `src/Scripts/CommandsWorld.cpp` | Resolve `PICKUPSAVE` for `013F`, `0140`, and `0141`. The original `SAFEHOU` thread requests the menu with `0260` and waits for completion or cancellation with `0261`. |
| `src/SaveGame/PcSave.cpp` | Use offsets in the second MAIN.SCM table to store 1,092 persistent variables alongside the script digest, player data, and checksum. |
| `src/Core/Game.cpp` | Restore variables before MAIN runs. The original script selects `INITSAV` and recreates threads and objects without serializing host pointers. |
| `src/SaveGame/GameStorage.cpp` | Restore the player, weapons, statistics, time, weather, interior, and entrances after the script returns control. |
| `src/Frontend/SavePages.cpp` | Handle VCS confirmation separately on SALF pages 9 (load), 10 (delete), and 16 (save). The extra title ID stays outside SA's save path. |

## Regression tests

Run `.\run.ps1 -Test -NoLaunch` for format and slot isolation checks. For live tests, run `.\run.ps1 -SaveTest <mode>` once per row in order. Close the previous test window before launching the next session. Reserve `build\save-regression\GTAVCSsf8.b` for these tests.

| Mode | Expected behavior |
|---|---|
| `store` | Start a new game, complete *Soldier* with travel assistance, approach the disk, and confirm slot eight. |
| `resume-cycle` | Load from the menu, change equipment and weather, and overwrite the slot at the disk. |
| `resume-cancel` | Reload, check player state, cancel a save, verify the unchanged digest, and leave the barracks. |
| `delete` | Confirm deletion on the native page and check that slot eight is gone. |

Run `python -B tools/check_saves.py <mode>` after each session, before starting the next. For a byte comparison, copy the test save to `build/before-cancel.b` before `resume-cancel` and run `python -B tools/check_saves.py resume-cancel --before build/before-cancel.b` afterwards.

Inspect `SAVE`, `CONTROL`, `ENEX`, and `GROUND` in `build/runtime.log` and `SLOTS` in `build/sandbox/host.log`. This sequence covers the barracks save point after the first mission.
