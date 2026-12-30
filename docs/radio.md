# Stories radio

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

The decoder outputs full-scale PCM. The channel applies the scripted level once, including during widescreen playback. The native music setting and additional attenuation remain effective. `hostDb` and `mixDb` report the native channel levels before and after adjustment, ahead of the master volume. `peak` measures decoded samples. Neither value measures speaker output. Dialogue uses a separate player.

## Verification

```powershell
ninja -j 5 install
.\run.ps1 -Smoke -Strict
```

Wait for `SMOKE end` and the full `MODELS bound` count of stream results before running `python -B -m tools.Validation.check_smoke`. Run `python -B -m tools.Validation.check_radio --smoke <pid>` to compare the native slot and displayed label. Check frames `210004`, `210005` and `210007` for Flash FM, V Rock and Fresh 105 FM. The driver skips opening scenes through input, uses a test vehicle and queues the tail of a real news bulletin to check station restoration. This run does not certify mission completion.

After closing the smoke instance, run the three-leg switch test.

```powershell
$env:STORIES_RADIO_TEST='1'
try { .\run.ps1 -SwitchTest LCS -Strict } finally { Remove-Item Env:STORIES_RADIO_TEST }
```

Wait for `STORIES TEST end pack=4 legs=2 capture=0` in `build/sandbox/host.log`. Run `python -B -m tools.Validation.check_radio <pid>` with the PID printed by the launcher. The test checks the native menu lookup, decoded signal, seek to 66 seconds, advancing SA clock and Radio Off on every leg. Manual listening and controller tests are separate checks.
