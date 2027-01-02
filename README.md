# San Andreas Stories Runtime (SASR)

## Overview

**San Andreas Stories** Runtime (SASR) adds a shared SCM runtime to San Andreas Legacy Framework (SALF) for *Grand Theft Auto: Vice City Stories* (VCS) and *Grand Theft Auto: Liberty City Stories* (LCS). Select a game in SALF's New Game menu. The virtual machine executes the original US PS2 `MAIN.SCM` bytecode.

The [native installer](docs/installation.md) in `SASR.asi` reads the selected US PS2 ISO, converts the assets and publishes the verified title for SALF. Both new games and save loads use the same installation path. Both titles use the same world, scheduler and host command handlers. Script coverage and gameplay fidelity remain incomplete. See [script verification](docs/stories.md) for test modes and limitations.

## Build instructions

1. Check out the project at `D:\dev\salf_ext` on Windows. The development launcher requires this path.
2. Install Ninja 1.10 or later, Python 3, and LLVM-MinGW with the i686 C++20 toolchain. Set `bin` and `gui` in [build.ninja](build.ninja) to the compiler directory and the Dear ImGui source directory.
3. Install the [local command definitions and build dependencies](docs/architecture.md#development-environment). Build the 32-bit plugins and SCM tool from PowerShell.

```powershell
Set-Location D:\dev\salf_ext
ninja
ninja headers
```

Ninja writes the shared runtime `SASR.asi`, `vcs.modloader.dll` and the developer tool `scm.exe` to `build\`. For a Full build, put the original SALF-1.1.0.zip, the tested x86 Ultimate ASI Loader as winmm.dll, and its MIT license as Ultimate-ASI-Loader.txt under `build\package-inputs\`. Run `ninja package` to create `build\release\SASR-Full.zip`. The player archive includes SALF 1.1.0 and the loader. Supply your own game executable and original discs.

SASR stores the [graphics settings](docs/post-effects.md) for both games in `scripts\SASR.ini`. SALF keeps its own settings in `scripts\SALF.ini`.

For an LCS installation test, place the SLUS-21423 image in the existing sandbox at `build\sandbox\update\gtalcs\Grand Theft Auto - Liberty City Stories (USA).iso`. The development launcher can select the menu row automatically. Players can select it directly without Python.

```powershell
.\run.ps1 -Build -LcsInstallTest
```

To prepare a playable VCS test build, you also need GTA San Andreas 1.0 US, SALF 1.0.0, a US PS2 VCS disc image (SLUS-21590), and the [local conversion tools](docs/architecture.md#development-environment). The repository does not include the games or all converter dependencies.

```powershell
# VCS only, including asset conversion
.\run.ps1 -Prepare -Test -NoLaunch

# Subsequent builds with the sandbox closed
.\run.ps1 -Build -Test -NoLaunch
```

Run [Start-Stories.cmd](Start-Stories.cmd) and choose **Grand Theft Auto: Vice City Stories** or **Liberty City Stories - SCM verification** in SALF. See the [test build guide](docs/test-build.md) for launch options.
