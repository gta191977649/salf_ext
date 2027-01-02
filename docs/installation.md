# San Andreas Stories Runtime

**Dev Build (Alpha)**. Bugs, crashes and incomplete missions are possible. Back up your saves before testing.

## Requirements

San Andreas Stories Runtime (SASR) extends San Andreas Legacy Framework (SALF) with an SCM runtime for Liberty City Stories and Vice City Stories. The Full ZIP includes **SALF 1.1.0** by _AG and the x86 [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) by ThirteenAG. Existing SALF 1.0.0 installations can also use this SASR runtime. Use a writable 32-bit GTA San Andreas 1.0 US single-player installation on 64-bit Windows and ensure the loader starts `scripts\SALF.asi` before `scripts\SASR.asi`.

| Required file | SHA-256 |
| --- | --- |
| `gta_sa.exe` (US Compact, 5,190,656 bytes) | `7aa540973455921444362ee9934cf33828c537bb81fc296e7693f41cdb6fde8f` |
| `gta_sa.exe` (US HOODLUM, 14,383,616 bytes, before LAA) | `a559aa772fd136379155efa71f00c47aad34bbfeae6196b0fe1047d0645cbd26` |
| `gta_sa.exe` (US HOODLUM, 14,383,616 bytes, LAA) | `f01a00ce950fa40ca1ed59df0e789848c6edcf6405456274965885d0929343ac` |
| `scripts\SALF.asi` (1.1.0, bundled) | `6b92c2256a2a62eb5c35c2e1ff327f989d13c1048e7cb53535cb49879fc20e06` |
| `scripts\SALF.asi` (1.0.0) | `41fb85518cf8ad4e24974015d9cab1308cb6ab6d1109e098b1e414e408012c9f` |

Use one matching executable and one matching SALF build. **HOODLUM requires SALF 1.1.0**. If SALF asks to enable Large Address Aware (LAA), back up the executable first. SALF can apply the flag and restart the game. The non-LAA hash above identifies the input before that prompt. The gameplay tests used LAA.

Check both files with `Get-FileHash .\gta_sa.exe, .\scripts\SALF.asi` in PowerShell. SALF provides the engine limits and world switching. Disable any separate limit adjuster, including fastman92 Limit Adjuster, before launching the game. Keep the SALF configuration intact. The public package excludes game executables, disc images and Mod Loader itself. The optional Mod Loader plugins for both projects are included. See [the original SALF readme](SALF/readme.txt) for its separate GTA III and Vice City setup.

If SALF is missing, unsupported or unavailable at startup, SASR displays a warning and stays inactive. Check the file versions, scripts folder and ASI load order before restarting. Multiplayer clients are unsupported.

## Installation and upgrade

1. Close the game and back up your user files and configuration.
2. Extract the entire Full ZIP beside gta_sa.exe. On a modded install, back up conflicting files such as bass.dll and winmm.dll first. If you already have a compatible ASI loader, skip winmm.dll. To keep SALF 1.0.0, use the runtime update instead of mixing SALF versions. Both ISO conversion pipelines are included in scripts/SASR.asi. Remove the obsolete scripts/StoriesInstaller.exe from older installations while the game is closed. SASR copies scripts/SASR.ini.default to scripts/SASR.ini only if the latter is missing.
3. With Mod Loader installed, keep just one copy of vcs.modloader.dll. If upgrading from modloader/.data/plugins/salf/vcs.modloader.dll, move the old plugin outside the game directory first. Install the packaged plugin under modloader/.data/plugins/sasr.
4. Select a Stories title from New Game or load a Stories save. SASR checks the installed files before asking for an image. The supported US PS2 discs are listed below.
5. If a disc is missing or invalid, select **[ Browse ]** and choose the ISO. Selection automatically starts verification. Cancelling the file picker leaves the prompt open. **[ Back ]** returns to the previous menu without installing. The chosen path applies only to this operation. Keep the image available for future repairs.
6. Select **[ I Acknowledged ]** to start installation or loading. The disclaimer appears once per game process across both titles. Back up modified files before consenting to repairs. In a running game, confirm the title switch after installation finishes.

| Title | Required disc | Optional automatic search folder |
| --- | --- | --- |
| Liberty City Stories | US PS2 ISO v1.01 (SLUS-21423) | `update\gtalcs\` |
| Vice City Stories | US PS2 ISO v1.00 (SLUS-21590) | `update\gtavcs\` |

The game opens the ISO read-only. It does not copy an external image into the game directory. Leave the image connected until installation finishes.

## Settings and saves

Open **OPTIONS → SALF SETTINGS → DEBUG MODE** above **BACK**. The switch defaults to **OFF**. When set to **ON**, Stories shows FPS, coordinates, weather, the interior ID and live messages. Press F10 to open or close the console, T for quick input and F8 to export opcode counts. Turning it off closes the console and disables debug shortcuts. Error reports remain available.

Leave SALF Settings to save the shared choice for VCS and LCS. If the SALF menu is disabled, close the game and set `DebugMode = On` or `DebugMode = Off` under `[General]` in `scripts\SASR.ini`. Older files without this entry default to **OFF**.

Use the SALF graphics page while playing a Stories title. If SettingsMenu is disabled in SALF.ini, open OPTIONS and select STORIES SETTINGS. Both menus use scripts/SASR.ini. Use left and right on the load and delete pages to switch games. Tab returns from a Stories list. Each title has separate slots in the native user directory. Keep MPACK4 and MPACK5 free for the Stories bootstraps.

## Release candidate scope

The test hosts use private user directories and the same ASI as the player package. The test launcher uses a windowed renderer. Fullscreen startup, third-party plugin combinations, all special vehicle behaviors, every cross-title load and mission completion have not been certified. Keep a backup of your saves before testing. Cancel a failed installation before confirming a world switch. If the game fails after the old world has been released, restart and select a title from New Game.

## Recovery

If the installer reports a conflict, cancel, check your ISO and existing mission packs, and inspect SASR/host.log. Keep any backup until the replacement works. To disable SASR, move SASR.asi and the optional vcs.modloader.dll outside the game directory while the game is closed. Preserve the update folders, original discs, settings and saves.
