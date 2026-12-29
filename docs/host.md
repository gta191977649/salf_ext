# VCS mission pack and host

The development launcher checks the game, SALF, and plugin versions before starting `D:\dev\salf_ext\build\sandbox\SALF-STORIES.exe`. The plugin runs only in this standalone sandbox. Keep it out of other game installations and multiplayer clients.

## Loading sequence

1. `tools/sandbox.py` creates the sandbox and its own `userfiles` directory. It preserves SA's `data\script\main.scm`, `gta.dat`, `default.dat`, and `peds.ide`. The host uses a separate single-instance identifier.
2. `tools/mission_pack.py` creates `MPACK.DAT`, `TEXT.GXT`, and `SCR.SCM` under `userfiles\MPACK\MPACK4`. Starting VCS from SALF selects pack 4 in SA's new game flow. The native `VCSBOOT` thread writes the `VCS4` marker and exits. The plugin checks the opened script, pack number, and marker to prevent fallback to the SA story.
3. The engine reads `update\gtavcs\data\gta_vcs.dat`, VCS character definitions, zones, and streaming directories. Shared models retain their original sectors. Two private indices filter out SA's streamed IPLs, road network, scripts, and radar tiles. VCS uses 144 PS2 radar tiles. The initial host setup uses empty path placeholders. SA city placements, zone progression, and military restrictions must stay inactive at Fort Baxter.
4. The VM reads the 8-byte header and 248,547 resident bytes from the unmodified `data/main.scm`. Opcode `0289` requests a mission segment. For example, segment 7 occupies 23,532 bytes starting at offset 261174. Each segment has independent validation, addressing, and caching. The offline scanner can check all 101 segments. The game loads them on demand and keeps SALF's initial camera and map callbacks.
5. The office uses `bx6466` indoors and `bx1518` for the exterior walls. Animation controls the cast and props. Packaging preserves the office's visible bounds and omits its six collision boxes to keep indoor walls clear of the outdoor spawn. The remaining local collision data stays intact. The outdoor ground model is `bx1513`.

## Skinned clump creation

The SA adapter installs [AnimInterpolator](../src/Platform/SA/AnimInterpolator.cpp) at the
`CClumpModelInfo::CreateInstance` call at `0x4C51A9` before title selection. It follows
[SilentPatch's approach](https://github.com/CookiePLMonster/SilentPatch/blob/dev/SilentPatchSA/SilentPatchSA.cpp#L1494-L1517)
for `RpAnimBlend`. Each node keeps the pose produced by its interpolation callback.
The generic RenderWare frame header would otherwise replace the first two quaternion
components with keyframe addresses, which can stretch geometry across the screen.
The same adapter serves every title using this SA path. UV animations keep their
original initialiser. The installer leaves a previously redirected call intact.

Run `ninja test` for synthetic low and high addresses and several hierarchy sizes.
For playback, run `.\run.ps1 -Build -PedTest -BackgroundTest` and check the current
PID section of `build/sandbox/host.log` for `ANIM_BLEND clump initialised`.
After `PED_TEST end`, run `python -B -m tools.Validation.check_peds`. The test covers
three actors in sequence, then samples all 32 bones of 24 simultaneous actors sharing
one model. Check `PED_CROWD` in `build/runtime.log` and `build/sandbox/probe/720300.bmp`.
`PED_FACGUM` identifies samples with native chewing animation during the jaw test.
Recheck mixed traffic separately for intermittent distortion.

## Diagnostics

Check `build\sandbox\host.log` for process paths and test frames, `build\runtime.log` for the latest session, and `build\previous.log` for the preceding session. Search for `HOST FAIL`, `FAULT`, `HALT`, and `BLOCKED`. A `PREVIEW` run covers only part of a mission.

Run `python -B tools/sandbox.py --verify` to compare the game and save directories with their original snapshots. This check leaves files in place.
