# Liberty City Stories installation and runtime checks

## Player installation

Place the local US PS2 SLUS-21423 image at `update\gtalcs\Grand Theft Auto - Liberty City Stories (USA).iso`. Start SALF and choose **Grand Theft Auto: Liberty City Stories** from New Game. The ASI uses the shipped `scripts\StoriesInstaller.exe` worker. The player needs no separate interpreter or command line. The menu accepts only the ISO. The development ZIP reader is isolated from this flow.

All title data and installation state live under `update\gtalcs`. The ASI checks the release and original script, starts the worker on a cold install, converts sound banks, verifies the complete inventory, and publishes the files. It asks before backing up and replacing conflicting files. Esc cancels preparation. The next installation can reuse verified stages. The original disc is read-only. A verified installation can start without reopening it.

## Asset boundaries

| Output | Runtime contract |
|---|---|
| `data/main.scm`, `data/script/missions.sha256` | The resident code and 118 mission segments retain original bytes and addresses. [CScriptImage](../src/Scripts/ScriptImage.cpp) validates both Stories name tables and resolves negative model references. |
| `models/gta3.img`, `models/gta3.dir`, `.install/roster.tsv` | [CModelStore](../src/Streaming/ModelStore.cpp) looks up a name key or reads a positive disc slot and its texture dictionary. No SCM parsing takes place during archive reads. |
| `data/city.dat`, `data/maps`, regional IMG files | Per-region meshes and texture dictionaries, original instance transforms, visibility states, interior records, and streamed COL3 models remain available for inspection. |
| `data/lcworld.dat`, `models/lcworld.img` | A separate exterior set groups placements into 64-unit cells to fit SA building limits. The converter rebases collision geometry and triangulates oriented boxes. Layer zero, interiors and swap states need separate runtime handling. Empty SA node sectors leave original navigation data in the title's path tables. |
| `anim`, `txd`, `models/radar.img` | Animation tracks, cutscene archives, frontend textures and original radar tiles. Unbound animation channels are retained separately. The source provides 63 radar tiles. |
| `audio`, `text`, `data` | Original bank and stream records, decoded sound effects, English text, weather, water, zones, paths, vehicles, handling and weapons. Archive verification alone does not test playback or driving. |

## Verification

Run the following commands from the project root with the local sandbox prepared.

```powershell
ninja all headers test test-stories
ninja install
.\run.ps1 -LcsInstallTest
ninja verify-lcs
```

The foreground test selects the normal menu row. Check `build/sandbox/host.log` for installation counts and the report path under `build/reports/lcs`. The strict startup checks the splash dictionary and loads a requested DFF and TXD through SA RenderWare. The first unsupported operation stops the session and restores temporary host state. F10 shows the trace and Esc returns to the menu.

The current stop is `CREATE_OBJECT_NO_OFFSET` (`02A0`). The frontend has no mounted LCS world to own a native object handle. The exterior set has not passed live world streaming, collision, player creation, input, playback, or mission acceptance. See [script verification](stories.md) for the isolated driver and the VCS regression check.
