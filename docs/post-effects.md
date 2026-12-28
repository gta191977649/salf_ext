# VCS post effects

[PostEffects.cpp](../src/Renderer/PostEffects.cpp) renders the VCS timecycle on D3D9. The pass order follows VCSPC. Shader math follows the calibrated SKYGFX-PS2 path in SkyGfx-VCS with GS radiosity, four filter passes, full intensity, colour and trails enabled, and history set to 32.

## SALF Settings → Graphics

The native Trails switch controls all titles. [DisplaySettings.cpp](../src/Frontend/DisplaySettings.cpp) adds YCbCr (PS2 Color Filter) below Trails to the same SALF row list for drawing and input. Left, right and confirm work on both switches. Back closes the category and leaving SALF Settings saves the changes. The SA Advanced page retains its original entries.

- III and VC use SALF's existing title effects.
- SA blends the previous filtered frame over its own colour pass at 32/255. It releases the history texture when disabled.
- VCS keeps the timecycle tint in both modes. Turning Trails off disables radiosity, the three offset draws and history. Ambient lighting then uses the ordinary world and object columns. Re-enabling starts with fresh history.

## VCS component colour

`VCS.YPbPr = 1` in `scripts/SALF.ini` enables the VCS display filter by default. The YCbCr switch changes this key for VCS only. Existing installations keep their value. SALF rewrites its flat configuration on startup and on settings changes. The root [VCSDisplay.asi](../src/Platform/SALF/DisplayConfig.cpp) reads the initial value before the scripts directory loads. [Settings.cpp](../src/Platform/SALF/Settings.cpp) restores the key after SALF finishes writing. Install both ASIs with `ninja install`.

[GradeDisplay](../src/Shader/PostEffects.hlsl) runs after the VCS world and HUD, before the debug overlay. It follows the full-range Rec. 601 matrix in SkyGfx-VCS ColourCorrection.hlsl. The RGB to YCbCr to RGB round trip retains the original chroma and luma. Switching it off can produce identical 8-bit pixels. The timecycle tint belongs to the earlier colour filter. Neither Trails history nor vehicle reflections include the final display pass.

## Host integration

[Callbacks.cpp](../src/Platform/SA/Callbacks.cpp) replaces the normal colour filter call inside SA's post effects and skips the later ordinary radiosity draw only after a successful VCS draw. The original call targets may already belong to SALF. Menus, night vision, infrared, darkness and CCTV use the existing chain. The separate darkness radiosity call and the subsequent HUD remain under SA control.

At the waterline, the VCS timecycle blends toward the hourly Sunny sample using SA's immersion factor, following VCSPC's mapping for weather 20. Water, player, vehicle and building rendering keep using the same sampled row. [WaterRender.cpp](../src/Platform/SA/WaterRender.cpp) samples water at the camera eye through SALF's existing camera query. SA compares the returned height to a point 0.4 units ahead, so the adapter translates the height by the same vertical offset. Rotating in place leaves immersion and water draw order stable. Player and vehicle water queries keep their original coordinates.

SA captures the scene before the colour filter. After a successful VCS pass, skip the underwater heat haze and ripple draws that would put that earlier capture back over the filtered frame. VCS retains the interpolated underwater timecycle, water geometry and frame history. Dry heat haze and the host fallback remain available.

The renderer uses the active session's interpolated [timecycle](../src/Renderer/TimeCycle.cpp). Field numbers below are zero-based. Extra colours can change tint and radiosity while leaving weather blur strength and displacement intact.

| Fields | Use |
| --- | --- |
| 35, 36 | Subtract the GS threshold, filter at 256 by 256, then add light with the timecycle intensity. Each axial or diagonal pass includes the three spans joining the four offset quads. |
| 47–49 | Add the half-byte-range RGB tint from the post-radiosity 512 by 512 snapshot. |
| 54, 55 | Blend three displaced samples from that same snapshot before tinting. Scale displacement against the PS2 640 by 448 display grid. |

[Solar coronas and clouds](world-rendering.md) draw in the world pass with either Trails setting. The timecycle, particle textures and native visibility determine their colour and brightness. The colour shader processes them with the rest of the scene.

The previous processed frame contributes 16/128 after tinting. A change of area or cutscene state, skipped processing, a gap of at least 180 ms, a new session or a new target size invalidates history. The host raster release callback drops default-pool resources before device reset. A failed draw falls back to the original filter until reset or session teardown.

The renderer approximates GS strip sampling with D3D9 textures. Game frame rate, scene lighting, materials and native SA effects can change the result. The pixel tests cover this compositing stage in isolation.

## Console pass order

SLUS-21590 at 0x1ACE40 calls the 256 by 256 radiosity pass at 0x32D880 before the overlay at 0x1ACDC8. The overlay calls 0x1ED220 with a 512 by 512 snapshot, the weather displacement and a blur multiplier of 0.4. The RGB inversions in the timecycle and overlay cancel. The shader therefore uses the original tint bytes shifted right once. The final display matrix is the SkyGfx-VCS FullRange output option and does not increase exposure.

## Verification

Run the following from the repository root with the installed VCS timecycle available. Ninja builds the shader compiler with LLVM-MinGW and embeds the compiled shader data in the ASI. The separate GPU test requires a windowed D3D9 HAL with shader model 3.

```powershell
ninja all headers
ninja test-post-effects
ninja test
ninja -t missingdeps all headers build/post_effects_test.exe
```

The [GPU test](../tests/Integration/PostEffectsTest.cpp) checks a bright edge, a displaced edge, temporal blending, area and cutscene boundaries, target and depth restoration, viewport and blend state, and a device reset between two sizes. It compares an RGB sample against an integer reference for each of the 192 installed weather rows.

Run `.\run.ps1 -Build -TrailsTest -WidescreenTest` in the sandbox. Check `TEST graphics changed=1 saved=1 restored=1 pass=1` in `host.log`. Frame 660000 shows Advanced. Frames 660001–660003 cover Graphics before changing both switches, after changing them and after restoring the original settings. The menu test stays in the frontend.

For the separate gameplay check, launch `.\run.ps1 -Build -MenuTest -WeatherTest -WidescreenTest`. Wait for ten weather samples, fifteen camera samples and weather release, then run `python -B -m tools.Validation.check_weather`. Frames 630010 and 630011 compare the centre and edge of the lens. Frames 630012–630015 cross the waterline and return above it. Frames 630016–630019 face the sun at 05:35, 06:35, 18:00 and 18:40. Frames 630020–630024 add foreground palms and 08:23 SUNNY views. The probe records both solar intensities and the cloud mask. It reads the cumulative successful draw count before the current frame renders. Counts must advance between samples. A fallback log line fails validation.
