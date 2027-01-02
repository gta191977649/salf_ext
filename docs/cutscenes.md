# Converting and checking the opening of Soldier

The original PS2 script supplies the scene name through opcode `01CB`. The installer builds `anim/cuts.dir` and `anim/cuts.img` from `PS2/MOCAPPS2.DIR` and `PS2/MOCAPPS2.IMG`. At runtime the CUT supplies the origin and subtitle timing, the DAT supplies camera samples, and the IFP validates clip names. SA plays retargeted skeletal clips from `vcoffice.ifp`. Character paths and facial data live in `.install/retarget/jera1`. The development tools produce `camera.bin` and `cues.tsv` for independent comparison. See [installed assets](pc-assets.md).

Run the following from the project root. The tools open the US SLUS-21590 image read-only. Keep the converted game data in `build/cinematics/jera1/` out of source distributions.

```powershell
python -B tools/player_assets.py --player-only
python -B tools/cutscenes.py --iso "D:\ps2_game\Grand Theft Auto - Vice City Stories (USA).iso"
python -B -m unittest discover -s tests -p test_cutscenes.py -v
```

Skip the first command if `build/player/vcsconv.exe` already exists. The example uses the default image path. Conversion uses the ISO reader and mission table from `tools/disc.py`, Python, NumPy, FFmpeg, `D:\dev\MTA-VCS\tools`, and that project's `street.img` as an SA skeleton reference. Override locations with `--converter`, `--ffmpeg`, or `--mta-tools`. The MTA client stays closed and the converter leaves the reference project untouched.

The tool checks SHA-256 hashes for 11 disc members before native conversion. The first run creates a cache and writes `manifest.json` last. Later runs reuse outputs only when hashes for the inputs, script, tools, and outputs match. Use `--force` to rebuild.

## Camera sources

| Sequence | Source | Runtime behavior |
|---|---|---|
| Convoy and base | Mission segment 7 at MAIN.SCM offset 261174 | Execute 11 fixed camera and target pairs with scripted interpolation, waits, and vehicle events. |
| Office | `JERA1.CUT`, `JERA1.CAM`, `JERA1.ANIM`, and dialogue | The mission requests the scene through a shared routine. Camera, actors, speech, and subtitles share a clock. |
| Outdoor conversation | Two more camera pairs and four lines in the same mission | The script triggers speech, movement, and turns before continuing. |

`script-cameras.json` indexes segment 7. `missionOffset` is relative to the segment and `fileOffset` to MAIN.SCM. Opcodes `00B9` and `00BA` form pairs. `02B4` supplies interpolation time. Adjacent rows may be separated by waits or branches. Follow the original control flow for playback.

The US script contains mission text key `JER_A1` and scene key `JERA1`. A running thread can have a different name. `INTRO.CAM` stays near the origin and corresponds to the `cstester` model. Static analysis found no link to the base opening. The converter excludes this camera and the startup movie from the convoy. Verify the branch with a runtime trace.

## Playback data

- `camera.bin` starts with little-endian `<4sIff` containing `CAM1`, 8,413 samples, 60 Hz, and 140.200012 seconds. Each `<8f` frame stores camera XYZ, target XYZ, roll, and FOV in degrees. Positions include the scene origin. The first and last frames include both endpoints. `scene.json` retains the four original curves and tangent control points.
- `dialogue.wav` contains 32 kHz stereo PCM16 from the office stream. It lasts 140.224 seconds, about 24 ms longer than the camera path. Use the camera update state to determine completion. `cues.tsv` has 34 headerless UTF-8 rows with tab-separated start and end milliseconds, subtitle key, and text.
- `scene.json` maps `actors.bindings` to matching DFF, TXD, and type files under `models/`. Both actors and the swivel chair use skeletons. Four props use rigid transforms. `actors.ifp` stores ANP3 local poses at 60 Hz. Match tracks by bone tag because the reference converter can add padding tracks.
- `faces/csjerry.bin` and `faces/csplr.bin` contain FAC1 data from PS2 models, skinning, and ANIM tracks. Each actor has 22 facial tracks and 306 affected vertices sampled 8,413 times at 60 Hz. Each vertex sample holds three 16-bit position offsets in units of 1/262144 meter and three 16-bit normal components. Check header, vertex order, model ID, and rest positions before loading.
- `src/Installer/ViceScenes.cpp` checks the jaw on both the actor and the clip. A body-only actor can borrow a clip with facial tracks. `src/Installer/ViceFace.cpp` evaluates the original head hierarchy, including mouth corners, and preserves mixed neck weights. The converted mesh transfers facial weights to the head so SA applies the jaw motion only once. `src/Animation/FacialAnimation.cpp` interpolates the samples using the dialogue clock.
- Runtime revision 5 includes 135 FAC1 files across 48 scenes from SLUS-21590. Revision 4 remains playable without the disc. Place the original US PS2 ISO in the VCS package directory and accept **Back up and repair** to rebuild the meshes and facial data together. Check Phil's close-up around 15 seconds with `./run.ps1 -Scene PHILA1 -Probe -BackgroundTest`.
- At 16 sample points the reference check compares encoded positions with full PS2 skeletal skinning. The tolerance is 0.005 mm. Inspect rendered frames with `-Probe` or `-OfficeAt 36`.
- `roots.bin` starts with `CSM1` and a little-endian `u16` track count. Each track has a null-terminated ASCII name, a `<HHHB` header (one channel, root tag 0, key count, stride 16), and `<H7e` keys. Each key holds a 120 Hz timestamp, half-precision quaternion XYZW, and local XYZ. IFP supplies actor orientation. Rigid props use the root rotation. Add the `scene.json` offset exactly once and hold the final frame of shorter prop clips.
- `exterior/bindings.json` maps branches 40–43 to speaker globals, subtitle keys, text, and duration. Four 12 kHz mono PCM16 WAVs come from `M_LOOKUP.BIN` and `SFX67_PS.SDT/RAW`. The mission schedules playback.

## Validation limits

The reference conversion checked seven bindings, 60 pose tracks, 3,039 skinned vertices, camera curves, root paths, audio duration, and cue timing. References included `import_cutscene.py`, `import_cutscene_actors.py`, `check_cutscene_native.py`, and `playback_c.lua`. Four synthetic checks run without cached game data. Four cache checks explicitly skip when inputs are missing.

Use [in-game tests](test-build.md#checking-camera-and-animation-timing) to verify actual script branches, scene placement, rendered actors, dialogue synchronization, exit behavior, and restored input.
