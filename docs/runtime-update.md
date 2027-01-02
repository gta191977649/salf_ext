# SASR runtime update

The runtime and full packages use the same native ASI. Both support new installations and repairs. Keep the original US PS2 ISO available for each title. Use **[ Browse ]** to choose an image for this installation only. SASR verifies the image before displaying **[ I Acknowledged ]** on the first Stories entry in each process.

## Supported host

Use GTA San Andreas 1.0 US Compact (5,190,656 bytes) with SALF 1.0.0 or 1.1.0 on 64-bit Windows. US 1.0 HOODLUM (14,383,616 bytes, Large Address Aware) requires SALF 1.1.0. The x86 ASI loader must load `scripts\SALF.asi` before `scripts\SASR.asi`.

## Update

1. Close the game and back up your settings and saves.
2. Copy the `scripts` folder into the game directory. Keep your active `scripts\SASR.ini`. SASR reads the default file only when the active configuration is missing.
3. If you use Mod Loader, keep one copy of `vcs.modloader.dll` under `modloader\.data\plugins\sasr`.
4. Keep your converted title directories and player profiles. Remove the obsolete installer executable from scripts. Existing verified assets load without an ISO. Keep your original discs for future conversions.
