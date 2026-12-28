# Victor and Fort Baxter assets

Run these commands from `D:\dev\salf_ext`. The converter opens the local US PS2 image read-only and writes game data to `build/player/` for local testing.

```powershell
python -B tools/player_assets.py --iso "D:\ps2_game\Grand Theft Auto - Vice City Stories (USA).iso"
python -B -m unittest discover -s tests -p "test_player*.py" -v
```

The reference run used Python 3.14.4, Pillow 11.3, and LLVM-MinGW i686. The pedestrian tools come from `D:\dev\MTA-VCS\tools` and the PS2 region converter from `D:\dev\mta_map_tools`. Use `--dev-root` to change their common parent. The first run builds a D3D9 version of `vcsconv.exe` from local librw and librwgta sources. Use `--compiler` to specify `i686-w64-mingw32-clang++.exe` and `--rebuild-converter` after editing native code.

## Inputs and cache

- `tools/disc.py` locates `MAIN.SCM`, `PS2/GAME.DTZ`, `GTA3PS2.IMG`, `MAINLA.LVZ`, and `MAINLA.IMG` and verifies each full SHA-256 digest. The converter finds `CREATE_PLAYER` in `INITPLA` through the original mission table. Its arguments center asset selection and collision tests. The plugin executes the mission and creates the player.
- On the reference disc, segment 4 at file offset 260875 specifies `(-1709.46948, -306.71759, 14.86540)` and stores the player in global 677. The streaming table locates `plr` in sector 23 of the shared archive and its textures in sector 0.
- `player.json` records source digests, location, asset indices, counts, and output hashes. Cache validation checks the image, Python tools, native converter, arguments, available IDs, and outputs. Repeated conversions produced matching DFF, TXD, IFP, and map hashes. Use `--force` to regenerate.
- `--player-only` prepares the character and animations for cutscene work using `player-only.json`. Run the default conversion before terrain tests.

## Engine inputs

| File | Contents |
|---|---|
| `victor.dff`, `victor.txd` | Uniformed character with 32 SA bone nodes, valid skin weights for all 1,149 vertices, and eight D3D9 textures. Load as a pedestrian and leave CJ's clothing parts intact. |
| `vcsvic.ifp` | ANP3 block `vcsvic` from group 30 with `ped_idle_stance`, `ped_walk_player`, `ped_run_player`, and `ped_sprint_civi`. |
| `baxter.img` | SA VER2 archive containing 81 DFFs, two TXDs, and `bxbase.col` with 8,441 triangles and 277 boxes in the default export. |
| `baxter.ide`, `baxter.ipl` | 103 placements. IDs start at 19000 and skip those declared in the IDE files under the specified `--sa` data directory. |
| `baxter.json` | PS2 model and entity IDs, SA model IDs, positions, IPL quaternions, interior IDs, and spawn ray results. |
| `baxter.col` | Unpadded copy of `bxbase.col` for offline tests. Load the collision library only once. |

Register IMG, IDE, and IPL entries in that order in the isolated sandbox so definitions precede placements. The scan cannot detect IDs allocated by other runtime plugins. Adjust `--first-id` if necessary. The converter leaves game directories untouched.

The default search radius is 320 meters around the scripted spawn. Render meshes and collision bodies can have different origins, so selection checks both bounds. Areas without detailed exterior meshes, the convoy, dynamic objects, and the full city need separate processing. Keep the SA map out of the test scene. Coordinates stay unchanged by default. If an isolated test uses `--z-offset`, apply the same offset to the player, camera, and props.

MAINLA swap record 702504715 assigns source entity 5793 exterior model 1518 and office model 6466. The test export uses areas 0 and 2 respectively. Switch areas as the camera enters and leaves. The source office has six collision boxes. See [host packaging](host.md) for their treatment in the playable pack.

## Validation limits

Eight offline tests examined the spawn, hashes, skin and skeleton, animation timing, map references, quaternions, malformed data, and ground coverage. World-space rays against the generated COL3 found upward-facing ground at six points around the spawn, office door, and convoy route. Spawn ground height was 13.58536, about 1.28 below the scripted position. Check loading, lighting, collision, movement, and camera transitions in the game separately.
