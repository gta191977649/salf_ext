# San Andreas Stories Runtime graphics

## SALF Settings → Graphics

The frontend keeps the native SALF controls. During play, Graphics opens the current game’s settings automatically. Select `Visual-Style` to fill in the rows below it. Editing one of those rows switches to `Custom` and updates that game's mix. Selecting `Custom` recalls the last mix even after a restart. Leave Settings to save. The first game frame uses the complete selection.

Each game starts with its own PS2 preset. The following defaults are provisional.

| Visual-Style | Rendering-Pipeline | Vehicle Pipeline | Timecycle | Trails | Blur | Color Filter | PS2 Color Correction |
| --- | --- | --- | --- | --- | --- | --- | --- |
| LCS-PS2 | LCS-PS2 | LCS | LCS | On | Off | Leeds PS2 | Off |
| LCS-PSP | LCS-PSP | LCS | LCS | Off | Off | Leeds PSP | Off |
| VCS-PS2 | VCS-PS2 | VCS | VCS | On | On | Leeds PS2 | Off |
| VCS-PSP | VCS-PSP | VCS | VCS | Off | Off | Leeds PSP | Off |
| SA-PC | SA-PC | SA-PC | SA | Off | Off | SA-PC | Off |

- [Rendering-Pipeline and Vehicle Pipeline](world-rendering.md) select separate draws. The active game retains geometry, culling, object behavior and scripts.
- In LCS, `Trails` controls afterimages and selects the alternate scene ambient pair with the LCS timecycle. `Blur` softens the current frame independently. Toggling Blur preserves frame history. Turning Trails off clears it.
- In VCS, `Blur` still controls both softening and afterimages. Selecting LCS-PS2 while playing VCS keeps Blur on. The active game determines which switch controls history, even with a custom timecycle. On tables with radiosity, `Trails` also controls the glow pass.
- `Color Filter` can also be set to `Off`. It runs before the HUD. Display correction runs after the HUD.
- Global Trails retains SALF's III and VC behavior and SA's 32/255 history blend.

[Settings.cpp](../src/Platform/SALF/Settings.cpp) saves `scripts\SASR.ini` through a temporary file. Each section, `[LCS]` or `[VCS]`, stores `VisualStyle` and the seven last Custom values. Named presets take their live values from [GraphicsSettings.cpp](../src/Renderer/GraphicsSettings.cpp). To edit individual fields directly, set `VisualStyle = Custom` with the game closed. The renderer uses the active profile's `YCbCrCorrection`. Save slots contain no graphics preferences.

The development installer keeps an existing `scripts\SASR.ini`. On upgrade it moves the previous Stories profile file to that path. If no profile exists, it installs the [default profiles](../SASR.ini). An enabled legacy `VCS.YCbCrCorrection` switch selects Custom with colour correction on for VCS only. SALF owns `scripts\SALF.ini` and its global `Trails` setting. SASR no longer appends game-specific keys to that file.

## Native SA-PC

The full SA-PC preset runs the host's sky, sun, clouds, ordinary coronas, engine post effects and display brightness. Native water, buildings, vehicle lighting, ped lighting, world lights and wet-road reflections use the active game's map. Gameplay weather commands, mission overlays and cutscene objects remain available.

In Custom, Timecycle selects the sky, sun orbit and weather colors. Rendering-Pipeline selects the world materials, water, entity lighting and wet-road rendering. Vehicle Pipeline remains independent. Selecting the SA-PC color filter runs the original two-color host callback once. Optional Stories Trails and Blur then operate on the filtered image. Changing a preset clears incompatible render history and the old sun's visibility state. No additional visibility control is required.

## Timecycle

The active game supplies the clock, weather transition and scripted palettes. [Weather.cpp](../src/Renderer/Weather.cpp) reads the other installed game's manifest and Mod Loader priorities without activating it. If that table is unavailable, Graphics displays the local substitute. The request survives. Re-enter the game after installing the table. Changing just the building pipeline requires no other assets.

LCS has 52 fields and VCS has 56, both with 192 hourly samples. LCS has no VCS radiosity fields. Its synthetic intensity is zero. Camera strength and offset are 64 and 0.188. Authored zeros survive. The SA source reads the live CColourSet after the engine has applied weather interpolation, area effects and brightness. The adapter exposes a read-only copy to mixed Stories effects and leaves the host solar vector and both post colors intact. Weather 7 and script palettes retain the active game's meaning. Fog start and far clip follow the selected sample. At 19:00 in rain the LCS values are −136 and 650, and the VCS values are 10 and 1150.

## PS2 Color Correction

[GradeDisplay](../src/Shader/PostEffects.hlsl) reads the composed Stories back buffer after the HUD and before the debug overlay. It can run without Trails or a prior world filter draw. The menu skips the pass. Device resources are created on demand, sampling uses nearest filtering, and the draw preserves alpha. The corrected output stays out of frame history and vehicle reflections.

The matrix follows aap SkyGfx's `ScreenFX::AVColourCorrection`. Convert RGB to Rec. 601 luma and signed chroma, map Y to Y × 219/255 + 16/255, scale Cb and Cr by 1.23, then convert to RGB and clamp once. Neutral black and white become 16 and 235. Saturated colours may still reach 0 or 255. The bloom kernel and timecycle tint remain unchanged.

## Host integration

[Callbacks.cpp](../src/Platform/SA/Callbacks.cpp) replaces the normal colour filter call inside SA's post effects and suppresses ordinary host radiosity when Trails is off or the Stories pass succeeded. The original call targets may already belong to SALF. Menus, night vision, infrared, darkness and CCTV use the existing chain. The separate darkness radiosity call and the subsequent HUD remain under SA control.

At the waterline, the VCS timecycle blends toward the hourly Sunny sample using SA's immersion factor, following VCSPC's mapping for weather 20. Water, player, vehicle and building rendering keep using the same sampled row. [WaterRender.cpp](../src/Platform/SA/WaterRender.cpp) samples water at the camera eye through SALF's existing camera query. SA compares the returned height to a point 0.4 units ahead, so the adapter translates the height by the same vertical offset. Rotating in place leaves immersion and water draw order stable. Player and vehicle water queries keep their original coordinates.

SA captures the scene before the colour filter. After a successful Stories pass, skip the underwater heat haze and ripple draws that would put that earlier capture back over the filtered frame. VCS retains the interpolated underwater timecycle, water geometry and frame history. Dry heat haze and the host fallback remain available.

The renderer uses the active session's interpolated [timecycle](../src/Renderer/TimeCycle.cpp). Field numbers below are zero-based. Extra colours can change tint and radiosity while leaving weather blur strength and displacement intact.

| Fields | Use |
| --- | --- |
| 35, 36 | Subtract the GS threshold, filter at 256 by 256, then add light with the timecycle intensity. Each axial or diagonal pass includes the three spans joining the four offset quads. |
| 47–49 | Both PS2 modes add a half-range tint from the snapshot. Leeds PSP uses a subtractive gain. SA-PC applies the host filter before any optional Stories passes. When using LCS PS2 data in PSP mode, scale attenuation by 14/128 to avoid removing most of the red channel. This is a compatibility approximation pending PSP captures. |
| 54, 55 | Blur strength and displacement. VCS uses the 640 by 448 display grid. LCS uses output pixels at higher resolutions. |

[Solar coronas and clouds](world-rendering.md) draw in the world pass with either Trails setting. The timecycle, particle textures and native visibility determine their colour and brightness. The colour shader processes them with the rest of the scene.

SLUS-21423 initializes the Trails setting at `0x3D0E50` to 1 and restores it from the saved options at `0x2F649C`. Scene lights at `0x1842A0` and `0x18431C` use the two ambient triples at timecycle offsets `0x2B18` and `0x2B24` when enabled. The ordinary pair starts at `0x2B00`. Sector lighting reads both building terms separately. The camera control at `0x3D0E5C` is independently enabled. The LCS table therefore uses the camera pass without adding the VCS threshold and bloom pass.

On the observed SLUS-21423 gameplay path, the camera raster for `0x192F78` was null. `0x1941B8` instead reaches `0x194178` and `0x1D17D8`. The latter reverses the earlier tint inversion at `0x1B930C` before the additive draw. At `0x3D0E60` the emulator reported displacement 0.188 and strength 64. The three white samples use FIX 32. The final tinted sample uses FIX 128.

SLUS-21423 sets a 640 by 448 viewport in `0x100120`. The exponent at `0x3D0E68` is 9, so `0x1D17D8` draws the camera copy into a 512 by 512 texture. Native-resolution LCS and all VCS sessions keep this copy.

When playing LCS above 640 columns or 448 rows, the renderer skips the 512 by 512 pass. The PS2 tint uses the original scene pixel at the output resolution, with the same GS white sprite modulation and byte rounding. Blur takes its three displaced samples from the same unmodified scene. The standard LCS offset stays at 0.188 output pixels per axis. Trails still blends full-resolution frame history separately.

The GPU test checks 720p, 1080p, 1440p and 2160p after device resets. With Blur off and a red tint byte of 64, a one-pixel grey line at RGB 128 must produce RGB (159, 128, 128) and leave adjacent black pixels black. The test covers horizontal and vertical lines, the independent Trails and Blur controls, and the one-pixel limit on Blur displacement.

SLUS-21423 calls the camera filter at `0x1941D8` and the display-buffer blend at `0x1941F8` before testing Trails at `0x194218`. The blend at `0x272348` reads the display buffer through `0x2D9A90` and halves the alpha byte. Assigning this blend to Trails and disabling softening by default in LCS are PC control choices.

The history approximation uses 14/128 for the LCS timecycle based on the camera alpha floor of 28 at `0x1948C0`, and 16/128 for the VCS and SA tables. A change of area or cutscene state, skipped processing, a gap of at least 180 ms, a new session or a new target size invalidates history. The host raster release callback drops default-pool resources before device reset. A failed draw falls back to the original filter until reset or session teardown.

The renderer approximates GS strip sampling with D3D9 textures. Game frame rate, scene lighting, materials and native SA effects can change the result. The pixel tests cover this compositing stage in isolation.

## Console pass order

SLUS-21590 at 0x1ACE40 calls the 256 by 256 radiosity pass at 0x32D880 before the overlay at 0x1ACDC8. The overlay calls 0x1ED220 with a 512 by 512 snapshot, the weather displacement and a blur multiplier of 0.4. The RGB inversions in the timecycle and overlay cancel. The shader therefore uses the original tint bytes shifted right once.

## Verification

Run the following from the repository root with the installed VCS timecycle available. Ninja builds the shader compiler with LLVM-MinGW and embeds the compiled shader data in the ASI. The separate GPU test requires a windowed D3D9 HAL with shader model 3.

```powershell
ninja all headers
ninja test-post-effects
ninja test
ninja -t missingdeps all headers build/post_effects_test.exe
```

The [GPU test](../tests/Integration/PostEffectsTest.cpp) checks a bright edge, a displaced edge, temporal blending, area and cutscene boundaries, target and depth restoration, viewport and blend state, and a device reset between two sizes. It compares an RGB sample against an integer reference for each of the 192 installed weather rows.

Run `.\run.ps1 -Build -TrailsTest -WidescreenTest` in the sandbox. Check `TEST graphics changed=1 saved=1 restored=1 pass=1` in `host.log`. Frame 660000 shows Advanced. Frames 660001–660003 cover the native Trails row before the change, after the change and after restoration. The menu test stays in the frontend. The GPU test also checks the independent display pass, neutral endpoints, saturated colours and clean Blur history.

For the active game's Graphics page, use `.\run.ps1 -Build -LcsStoryTest -GraphicsTest` or `.\run.ps1 -Build -GraphicsTest`. The probe cycles all five presets and Custom, checks the resolved options against the live frame, then waits for pause to be available. Frames 660004 and 660005 show the active profile and the next preset. Check `TEST graphics cycle restored=1 pass=1` and `TEST graphics pause category=1 restored=1 pass=1` in the current session. The probe restores the original preset and leaves the Custom fields alone.

For the separate gameplay check, launch `.\run.ps1 -Build -MenuTest -WeatherTest -WidescreenTest`. Wait for ten weather samples, fifteen camera samples and weather release, then run `python -B -m tools.Validation.check_weather`. Frames 630010 and 630011 compare the centre and edge of the lens. Frames 630012–630015 cross the waterline and return above it. Frames 630016–630019 face the sun at 05:35, 06:35, 18:00 and 18:40. Frames 630020–630024 add foreground palms and 08:23 SUNNY views. The probe records both solar intensities and the cloud mask. It reads the cumulative successful draw count before the current frame renders. Counts must advance between samples. A fallback log line fails validation.

With Trails enabled, frames 630025–630027 replay three SUNNY Fort Baxter camera poses recorded in PCSX2 for SLUS-21590 at 08:23, 19:15 and 19:20. Each pair uses one back buffer. The first read precedes the correction draw. The second read (630125–630127) follows it. The probe temporarily enables the setting in memory and restores the previous value before presenting. Check the actual camera positions, weather and cloud masking in the three `DISPLAY TEST` lines. Character positions, field of view and clouds can differ across engines. Run `python -B -m tools.Validation.check_colour_correction` before the next probe session to compare all three pairs to the reference matrix. Each channel must be within one RGB level.

## Native comparison probe

For a controlled rendering check, set the process environment variable `STORIES_NATIVE_GRAPHICS=1` and run `.\run.ps1 -Build -LcsStoryTest -GraphicsTest` or `.\run.ps1 -Build -GraphicsTest` in separate sessions. Remove the variable afterwards. The optional camera sequence requests the game's intro skip through its own input handler. These are assisted rendering tests and do not verify mission progression.

Archive previous numbered BMPs from `build/sandbox/probe` before starting. The capture writer only creates new files. The probe waits for 12.5 seconds of continuous visible gameplay with player control. SA skips scene rendering at full fade, even when a script has briefly returned control between scenes.

Even frames 820000 through 820030 show SA-PC. The next odd frame calls the original sky, corona, color and radiosity callbacks directly in the same world. A few simulation frames separate the samples. Moving traffic, clouds and lens flare can differ. The direct samples use the same SA day/night building data, so the geometry checks are independent of the image comparison.

Match each `TEST render` line to its `PROBE frame` in the current session of `host.log`. The per-shot result checks zero fade, camera position within 0.01 game units, the resolved preset and the expected callbacks. Direct reference frames bypass the callback flags. The final result also includes the building and collision checks. With `STORIES_SECTOR_TEST=1`, the [Portland sequence](lcs-conversion.md) replaces the standard views and adds LCS-PS2 shots 820032–820040 and SA-PC shots 820041–820043. Inspect the saved images separately for visual differences.

The first six pairs cover two historical horizon views, three shots aimed at the live SA sun, and a reverse angle. The next eight sample the same street at 05:59, 06:30, 07:00, 12:00, 20:00, 20:30, 21:00 and midnight. The final two cover cloudy sky and rain. Require `TEST native complete pairs=16 pass=1`, both graphics restoration checks, and zero building errors. Geometry outside the current view can retain an earlier balance until SA processes it again.
