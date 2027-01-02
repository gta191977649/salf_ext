# VCS mission pack and host

The development launcher checks the game, SALF, and plugin versions before starting `D:\dev\salf_ext\build\sandbox\SASR.exe`. Keep development builds under `build\sandbox` and out of other game installations and multiplayer clients.

## Supported executables

The player runtime checks the executable and SALF hashes in [installation.md](installation.md) before selecting any version-specific addresses. The default development launcher uses Compact. With SALF 1.1.0, HOODLUM uses the same callable entry points, but the CdStream wait section and the path request call are inside relocated functions. Test both the model count and path base at startup. The first launch of an unmodified HOODLUM executable requires SALF's Large Address Aware restart before running the gameplay checks.

For a release check, use a clean integrated sandbox with the bundled loader and no Stories content. Verify a missing-disc prompt, then test both title installations from US PS2 images. Check the five-title save selector and the shared DEBUG MODE setting after switching titles. A successful installation or menu test does not establish mission completion.

## Native SA startup with and without SALF

Run the two host checks separately from the project root. Both use the same `build\SASR.asi`. The checks do not install either Stories title.

```powershell
.\run.ps1 -Build -HostTest Standalone
.\run.ps1 -HostTest SALF
python -B -m tools.Build.sandbox --verify
```

| Host test | Directory under `build\sandbox` | Expected model slots | First path resource ID | New Game screen |
| --- | --- | ---: | ---: | --- |
| `Standalone` | `standalone` | 20000 | 25511 | Disabled after the missing SALF warning |
| `SALF` | `integrated` | 32000 | 64658 | 7, game selection |

The source is the local SA test installation. The standalone copy omits SALF, its extra games, Mod Loader and all mission packs. The integrated copy adds the verified SALF build and its III and VC data. Each host has its own window identity, `userfiles` and `host.log`. Allow about 13 GB for both copies. Use `-NoLaunch` to stage and check the files only.

For a live test, the launcher temporarily supplies the sandbox DXVK wrapper and WindowedMode on a private desktop. These helpers avoid exclusive fullscreen and are removed after the test. The integrated probe uses the native New Game action, selects SA and requests a normal exit after 60 gameplay frames with a player, pack 0 and no active Stories resources. It checks the current process log for the host layout at attachment, frontend and first world frame, the private save prefix and normal shutdown.

The standalone negative control reads and dismisses the actual missing SALF dialog, checks that it lists the supported versions and confirms SASR did not install its game hooks. The launcher then ends only the verified test process. SALF supplies the engine limits and restart dispatcher. For the integrated test require `HOST SALF <version> models=32000 paths=64658 ready=1` with the tested SALF version (1.0.0 or 1.1.0) and five New Game entries. See [installation.md](installation.md) for the required builds.

This assisted check does not verify exclusive fullscreen, Stories installation, world switching or mission completion. Run `ninja package` to build and verify `build/release/SASR-Full.zip`.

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

### Fatal errors

`SASR.asi` installs a process-wide Windows exception filter and a reporting thread when the host attaches. Both remain active across the frontend, title changes and shutdown. A fatal exception on any thread, an explicit host stop or a call to the plugin's C++ termination handler ends the session. Handled exceptions and the script debugger retain their existing paths.

During manual play, use **Copy Report** to copy the text, **Open Folder** to locate the files and **Close Game** to end the process. Closing the window also ends the game. A background test launched with `-stories-background-test` writes the files and exits automatically. Minimizing a manual session keeps the dialog enabled.

Look in `CrashReports` next to the game executable. Files use the process creation time, process ID, thread ID and a collision counter. Existing reports are never replaced or rotated. Remove them manually when no longer needed. Dumps can contain private process data. Review files before sharing them.

The text includes the exception address, module offset, registers, last available frame and a best-effort x86 stack. With no frame chain, executable addresses on the stack are unverified candidates. A host stop records the reason without inventing a fault address. The report points to the small dump, including an existing SALF dump when its session, PID, thread, exception code and address match. SALF may independently log first-chance events in `scripts\SALF\Dumps`.

The reporter runs inside the game. Failures before its worker starts can leave only a short text report. Loader deadlocks, memory corruption, a later replacement of the Windows filter, fail-fast termination and external process termination can prevent reporting. The reporting deadline is 30 seconds until the dialog opens. The player can then take as much time as needed.

For a controlled test, build with `ninja all headers` and use the isolated `build\sandbox\drive\SASR.exe` with the matching `scripts\SASR.asi`. Use the private desktop launcher with `-stories-probe -stories-background-test -stories-strict -stories-menu-test -stories-auto -stories-trace-only` and one `-stories-crash-test=` value. These probes are limited to the drive sandbox. They deliberately end the test session except for `recover`.

| Value | Expected result |
| --- | --- |
| `main`, `worker` | Read violation at target `0x00001234` on the selected thread, exit `0xC0000005`. Verify the dump's exception stream against the text. |
| `stop`, `terminate` | Explicit reason, no exception stream, exit `0x56534301`. |
| `switch` | Add `-stories-switch=5 -stories-from-vcs=1`. Verify the report identifies LCS after leaving VCS. |
| `recover` | The handled test exception logs `CRASH TEST recovered`. No report is created. |

For the native titles, use `-stories-probe -stories-background-test -stories-host-test -stories-trace-only` with `-stories-crash-test=main` for SA, `-stories-crash-test=main-iii` for III or `-stories-crash-test=main-vc` for VC. Check that the host entered the world and the last frame identifies the selected title. The reporting snapshot uses SALF's versioned `currentGame` function for those titles. The active save tab can differ from the running game.
