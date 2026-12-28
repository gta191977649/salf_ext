# San Andreas Legacy Framework (SALF) Extended

## Overview

SALF VCS is an early technical demo that extends the San Andreas Legacy Framework (SALF) with an SCM virtual machine for *Grand Theft Auto: Vice City Stories* (VCS).

The virtual machine runs the original PS2 `MAIN.SCM` bytecode unchanged, so the original scripts drive each mission. The San Andreas engine loads the models, maps, animations, and audio converted from your VCS disc. Some opcodes and missions are still unsupported.

## Build instructions

1. Check out the project at `D:\dev\salf_ext` on Windows. The development launcher requires this path.
2. Install Ninja 1.10 or later, Python 3, and LLVM-MinGW with the i686 C++20 toolchain. Set `bin` and `gui` in [build.ninja](build.ninja) to the compiler directory and the Dear ImGui source directory.
3. Build the 32-bit plugins and SCM tool from PowerShell.

```powershell
Set-Location D:\dev\salf_ext
ninja
ninja headers
```

Ninja writes `SALF.VCS.asi`, `VCSDisplay.asi`, `vcs.modloader.dll`, and `scm.exe` to `build\`.

To prepare a playable test build, you also need GTA San Andreas 1.0 US, SALF 1.0.0, a US PS2 VCS disc image (SLUS-21590), and the [local conversion tools](docs/architecture.md#development-environment). The repository does not include the games or all converter dependencies.

```powershell
# First build, including asset conversion
.\run.ps1 -Prepare -Test -NoLaunch

# Subsequent builds with the sandbox closed
.\run.ps1 -Build -Test -NoLaunch
```

Run [Start-VCS.cmd](Start-VCS.cmd) and select **Vice City Stories** in SALF. See the [test build guide](docs/test-build.md) for launch options and verification.
