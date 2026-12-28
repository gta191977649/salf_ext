# VCS pager

## Assets and rendering

Core 13 extracts the four US PS2 font rasters from the font dictionary in `PS2/GAME.DTZ` into `models/fonts.txd`. An older installation needs its source ISO once to install the missing dictionary. The installer verifies and reuses matching files. After installation, the pager only reads installed game assets.

`CHud` resolves `pager` from `models/hud.txd` and `pagertext` from `models/fonts.txd` through the active SALF override map. The dictionaries belong to the VCS world. SA draws the device and glyphs with its native sprite renderer. The 14 glyphs use the 16-column, 22-pixel row spacing of the PS2 atlas. Help text moves the pager down. Each slide-in requests the same VCS sound as SCM `00D9` with sound ID 34. The original US executable requests event `0x65` at `00322D44` and selects bank 0 sample 230 at `001C5794`. The installer decodes the `pagermono` VAG from `AUDIO/SET0/SFX0_PS.SDT` and its matching RAW file into `audio/sfx/pager.wav` (11,025 Hz, 7,112 mono PCM samples). A missing sample is logged without replaying an unrelated SA sound. The VCS Mod Loader can override this WAV. The pager uses the SA sound effects volume.

## SCM commands

| US opcode | Arguments | Behavior |
| --- | --- | --- |
| `0472` | GXT key, ms per character, priority, 0 | Insert ahead of lower priorities and preserve equal-priority order. At capacity, a higher priority message displaces the tail. |
| `0473` | GXT key, number, ms per character, priority, 0 | Expand the number before computing the scroll length. Append at the first available slot. |
| `0474` | None | Test whether the pager is on screen, including its slide. Sanny names this command `IS_HELP_MESSAGE_BEING_DISPLAYED`. The PS2 runtime alias is `IS_PAGER_DISPLAYED`. |
| `04E0` | None | Empty the pager queue without affecting SA prints, help or big messages. |

The last parameter is zero at every call site in the US script. Unverified nonzero values go through the normal unsupported command path. A full queue can reject a notification without stopping the script.

`CPager` owns up to eight messages and their scroll progress. The display advances in game milliseconds. Hiding the HUD restarts the active line when it returns. Pausing suspends progress. Changing mission text tables cannot invalidate an already queued message.

## Regression checks

Run each command from the project root with the lab closed before launching a session.

- `ninja -j8 test` checks the converted assets, original script operands, queue ordering, preemption, capacity, numeric expansion, timing, redisplay and clearing.
- `.\run.ps1 -DebugConsole -MenuTest -StoryTest` runs the first two missions with automated travel, vehicle entry and combat. Wait for the follow-up resident pager message. Run `python -B -m tools.Validation.story --require-first-two` to verify mission results. Review the `PAGER` and `PAGER_TEST` records in `build/runtime.log` and frames 660007, 660000, 660017 and 660010 in `build/sandbox/probe`.
- `.\run.ps1 -DebugConsole -PagerTest` skips the intro and exercises the real numbered and clear instructions using a separate script context. The amount is a test input and cannot change player cash. Frames 661001 and 661002 show the amount and the cleared HUD. The test also checks the water predicate on an available vehicle. Look for `PAGER_TEST passed`.

The command addresses used in fixtures live only in the tests. Normal gameplay follows the installed PS2 script and its own locals.

## PS2 script audio

The core installer reads the US disc during conversion. It publishes nine short WAV cues under `audio/sfx` and 29 additional VB files under `audio/streams`. A previously installed core still works without a disc. Returning the US ISO for an upgrade adds missing files. Existing files and original archives are preserved. The game can play installed assets after the ISO is removed.

- `00D9` handles frontend IDs 1, 7–10, 13, 14, 16, 34 and 71. IDs 68 and 69 use bank 0 samples 163 and 164 at the script mixer rate of 20,159 Hz. Their gain depends on listener distance. The WAV stereo mix combines the original left, right and centre voices. The game does not reproduce PS2 surround output or the complete positional mixer.
- `0417` adds a sphere in original world coordinates. On foot, the first containing sphere selects a stream, with linear attenuation toward the boundary. `0418` removes the first exact centre match. Scripts can remove an already cleared zone. These operations do not change the saved car station.
- `0356` retains the Sanny Builder name `PLAY_BRIDGE_STATUS_MP3`. SLUS-21590 adds 33 to the bulletin index. Entries 33 through 52 in `MODULES/CDSTREAM.IRX` name `AUDIO/NEWS/NEWS_1.VB` through `NEWS_20.VB`. The adapter queues a single bulletin for vehicle radio, then resumes the selected station. The playback schedule is an approximation. Forced story radio takes priority.
- Run `ninja build/check_assets.exe` and `.\build\check_assets.exe --check-audio "<US ISO path>"` to check the PCM digest and stream catalog without installing. Run `.\run.ps1 -DebugConsole -Strict -PagerTest` for a dedicated in-game check of the message lifecycle and isolated original audio instructions. Look for `AUDIO_TEST passed` and `PAGER_TEST passed` in `build/runtime.log` and `PAGER activate` in `build/sandbox/host.log`.
