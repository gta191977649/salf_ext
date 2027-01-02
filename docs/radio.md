# San Andreas Stories Runtime radio

## Sources

The package generator writes a `#STORIES RADIO` entry into each `data/gta.dat`. The file it references, `audio/config/radio.dat`, maps zero-based script channels to `MAIN` GXT keys and paths relative to `#STORIES AUDIO`. `#STORIES GAME_TEXT` selects the title's GXT. The runtime reads the existing PS2 stereo ADPCM files directly. It does not install tracks into the user's SA music directory.

| Game | Dial | Off | News | Zone streams |
| --- | --- | --- | --- | --- |
| VCS | 0–8 | 9 | 33–52 | 21–29 |
| LCS | 0–9 | 10 | 33–46 | None |

For older sandbox packages, run the following command once with the game closed. It adds missing declarations, preserves an existing catalog and leaves private receipts alone.

```powershell
python -B -m tools.Installer.radio build/sandbox/update/gtavcs build/sandbox/update/gtalcs
```

Use `modloader/<mod>/gtavcs/` or `modloader/<mod>/gtalcs/` for replacements. The resolver uses the catalog or stream basename within that title. Keep both the slot numbers and the stream format. Each 16 KiB pair contains two 8 KiB channels at 32 kHz. Invalid paths, missing labels and incomplete pairs are reported in the runtime log. A malformed catalog disables Stories radio for that session.

## Ownership

[RadioTrackManager.cpp](../src/Audio/RadioTrackManager.cpp) owns the SCM channel, saved offsets, car state, zone selection and queued news. [Radio.cpp](../src/Platform/SA/Radio.cpp) maps stations to the native dial and keeps SA vehicle auto-selection, the HUD and pause menu aligned. SA manages the transport, streaming thread, DirectSound channel, pause and music master volume. Continuous Stories broadcasts already contain their own programming, so the SA track concatenation step is disabled for these broadcasts.

A tagged radio request selects [StoriesDecoder.cpp](../src/Audio/StoriesDecoder.cpp) through the native user-track loader. Ordinary requests go to the original loader. A decoder owns one pair of compressed blocks and the two predictor histories. Only a shared playback record crosses to the streaming thread. A world change cancels the old request. The native station lookup remains available outside Stories.

The decoder outputs full-scale PCM. Vehicle stations, news, menu previews and script-selected stations retain the level from SA's `CAERadioTrackManager::UpdateRadioVolumes`, including dialogue ducking and widescreen attenuation. Only positional broadcasts apply an extra distance gain. SA applies the **Radio Volume** slider once through the music master (0–64). `hostDb` and `mixDb` report channel levels before and after distance attenuation, ahead of the master volume. `peak` measures decoded samples. Neither value measures speaker output. Dialogue uses a separate player.

## Vehicle stations

The tuner belongs to a live vehicle. Its key includes the SA pool generation, so reusing a freed slot does not inherit the previous vehicle's station. A manual change, including Radio Off, stays with that instance until it is removed. The dial uses Stories model IDs for the active title. Two vehicles with the same model can have different settings.

The US PS2 constructors at `SLUS_215.90` 0x3F3790 and `SLUS_214.23` 0x327640 normally select a random station. The runtime derives this choice from the vehicle's random seed to avoid consuming SA gameplay random numbers. The Freeway and Angel use station 4 on both dials, which means VCFL Radio in VCS and LIPS 106 in LCS. Vehicles with a police dispatch receiver or no receiver keep the music dial disabled. This restriction does not provide dispatch speech.

The ASI installer reads the two preferred channels per driver and VCS model overrides from the local disc's `GAME.DTZ`. It extracts the model ranges, fixed channels, favourite-station drivers and receiver restrictions from the verified US executable. The combined cache is `.install/source/radio-v2.dat`. A read-only session can read the same table directly from the disc for an older installation. If both sources are absent, the runtime logs the missing profiles and falls back to the per-vehicle seed without model or driver preferences. An NPC's selection survives a driver change to the player. Attached-passenger script audio and ordinary vehicle tuning use separate state.

## Broadcast time

VCS and LCS use the same station clock. The initial position varies by session and channel unless the script has already selected a position. While tuned, the SA audio cursor supplies the current position. When the player leaves a vehicle or changes stations, the manager records the cursor and the script clock. Elapsed game time advances each untuned station, wrapping at the end of its own stream. A script seek replaces the saved position. News and fixed audio zones keep their own playback rules.

## Verification

```powershell
ninja -j 5 install
.\run.ps1 -Smoke -Strict
```

Wait for `SMOKE end` and the full `MODELS bound` count of stream results before running `python -B -m tools.Validation.check_smoke`. Run `python -B -m tools.Validation.check_radio --smoke <pid>` to compare the native slot and displayed label. The smoke driver records the entry channel and selects Flash FM for the HUD sweep. Check frames `210004`, `210005` and `210007` for Flash FM, V Rock and Fresh 105 FM. The driver skips opening scenes through input, uses a test vehicle and queues the tail of a real news bulletin to check station restoration. This run does not certify mission completion.

After closing the smoke instance, run the three-leg switch test.

```powershell
$env:STORIES_RADIO_TEST='1'
try { .\run.ps1 -SwitchTest LCS -Strict } finally { Remove-Item Env:STORIES_RADIO_TEST }
```

Wait for `STORIES TEST end pack=4 legs=2 capture=0` in `build/sandbox/host.log`. Run `python -B -m tools.Validation.check_radio <pid>` with the PID printed by the launcher. The assisted test checks the native police vehicle selector, the VCS bike and rider, two Freeway instances with independent tuning, an NPC driver's station, the native menu lookup, decoded signal, seek to 66 seconds, advancing SA clock, elapsed time while tuned away and Radio Off on every leg. It uses the normal intro skip input and temporarily selects the bike rotation for the native selector check. Manual listening and controller tests are separate checks.
