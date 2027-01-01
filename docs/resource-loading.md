# San Andreas Stories Runtime resource loading

## Selecting a package

SASR registers VCS as MPACK4 and LCS as MPACK5 in the SALF menu. The frontend searches one level below the SA `update` directory. The selected package needs a unique `data/gta.dat` with one `#STORIES GAME VCS` or `#STORIES GAME LCS` line. A missing marker in a managed package, a conflicting receipt or duplicate title stops preparation. The converter can discover a first installation by verifying the US PS2 ISO. A verified installation can start with the disc removed.

The ASI resolves paths from the SA root. For example, these lines belong to the VCS package.

```text
#STORIES GAME VCS
#STORIES HANDLING UPDATE\GTAVCS\DATA\HANDLING.CFG
#STORIES DEFAULT UPDATE\GTAVCS\DATA\DEFAULT.DAT
#STORIES BIND MODELS
IMG UPDATE\GTAVCS\MODELS\GTA3.IMG
IMG UPDATE\GTAVCS\MODELS\WORLD.IMG
```

The sample is an excerpt. Keep all generated roles. Use backslashes, one path per declaration and no spaces in paths. Keep each IMG operand within 38 bytes. SA reserves two of eight archives for the host. Keep IMG and IDE declarations before the first IPL. The SA loader opens the selected default list, then the world list. `#STORIES` comments supply paths for files outside the native grammar. `BIND MODELS` connects the next IMG to direct model reads. The LCS reader reads the effective VER2 index after any archive replacement.

[PackageLocator.cpp](../src/Installer/PackageLocator.cpp) handles discovery, migration and publication. [ResourceManifest.cpp](../src/Core/ResourceManifest.cpp) checks the native lists, role declarations, traversal, missing files and duplicate archives. The frontend prepares a candidate while the old world remains active. The selected session owns the paths from the start of the native loading sequence through teardown. A changed manifest or archive prevents the VCS script-only restart shortcut.

## Conversion and editing

[sa_package.py](../tools/Installer/sa_package.py) consumes the verified disc outputs. Legacy lists and unmodified archives remain installer inputs. `data/story.dat` takes precedence over `data/gta_vcs.dat` in VCS migration. LCS uses `data/gta_lcs.dat`. Edit the live `data/gta.dat`. Its initial template is `.install/stock.dat`. The installer publishes generated files with its staging, backup and rollback path. The base inventory remains separate from `.install/package.sha256`. Existing live lists and handling files survive package preparation. A manually relocated package needs its SA-relative paths updated in both load lists.

[model_names.py](../tools/Installer/model_names.py) merges `hashes.inc` and `vcs_hashes.inc` from `D:\dev\librwgta\tools\storiesconv` into one checked dictionary at build time. Conversion uses the local game's model keys. It renames eligible world models in the IDE, IPL, IMG directory, DFF frame and COL3 records together. Ambiguous names, split variants, host conflicts, grouped render cells and dedicated script assets keep their stable identifiers. The mapping in `data/maps/models.tsv` records the role, source ID, SA slot, legacy name, active name, key and lookup result. A legacy installation without an available ISO can retain generated names.

The VCS publisher resolves physics names from the final `data/full/bindings.tsv` after stock model conflicts have been settled. It preserves the source `data/object.dat` and writes `data/full/object.dat` for the `#STORIES OBJECT` directive. Each physics row must resolve to one active IDE model. The loader also resolves legacy names for older packages. This lets SA create garage door dummies with their original collision response when it processes the IPLs.

Run `python -B -m tools.Installer.stock_slots build/sandbox/update/gtavcs` to update a generated sandbox manifest that still selects the original profile file. Run `python -B -m tools.Validation.check_vcs_map` with the US disc in the package directory to check source keys, placements, DFF frames, collision names, physics rows and weapon archives.

## Vehicle handling

Both games use [handling.py](../tools/Installer/handling.py) to convert compiled PS2 profiles to `data/handling.cfg`. The converter starts from the local SA handling template, preserves its 210 standard vehicle names and special sections, and writes one name and 35 fields per standard row. Several source models may share a host chassis. The converter uses spare SA keys for distinct profiles and `;STORIES` comments to bind the original ID to its key. VCS also carries `;GEARS` comments for the original gear speeds. Preserve these comments when editing. Keep the file within its game package.

[HandlingDataMgr.cpp](../src/Streaming/HandlingDataMgr.cpp) reads the same format in both games. It converts acceleration, brake force, top speed and collision damage to engine units. The vehicle adapter applies mass, turn mass, traction, acceleration, inertia, speed limits, drive, engine, gears, brakes, steering and collision damage on compatible SA chassis. LCS and edited VCS speed or gear counts use SA's transmission routine. Suspension, model flags, lighting, animation and unsupported vehicle classes retain host behavior. The adapter restores the original handling pointer when the world unloads.

The private source table is `.install/source/handling.ps2`. The original VCS auxiliary vehicle, weapon and audio records now live in `data/vehicles.tsv`, `data/weapon.dat` and `data/vehaudio.dat`. SA continues to read its vehicle definitions from `data/vehicles.ide`. The LCS decoder inventory retains its original table identity. The installer maps that record to the private source table.

## Mod Loader

A single enabled mod can contain both title folders.

```text
modloader/MyPack/
  gtavcs/
    dr_trailerpark.dff
    vcs0.txd
    data/handling.cfg
  gtalcs/
    hangardoor1.dff
    lct56.txd
    data/handling.cfg
```

Replace existing DFF and TXD members by filename. Legacy aliases such as `vcw1818.dff` and `lcp448.dff` resolve before priority comparison. Higher enabled priority wins. Equal priorities use the relative path as a deterministic tie-breaker. Both titles accept `timecyc.dat` with the matching column layout. VCS keeps its icon and supported WAV overrides. Handling replacements use the selected game's complete generated format. No mod registers new models or archives. The adapter rebuilds affected archives under `.mods` and rewrites only the corresponding IMG operands in a derived load list. The live DAT and original archives stay intact.

## Verification

Run these commands from the project root. Launch each foreground game test separately and close the first test before starting the second.

```powershell
ninja all headers install
ninja test test-stories verify-installed-iso verify-lcs
build/check_assets.exe --check-package VCS
build/check_assets.exe --check-package LCS
.\run.ps1 -MenuTest -Strict -Probe
.\run.ps1 -LcsStoryTest -Strict -Probe
```

Check `build/sandbox/host.log` for the selected manifest, archives, player initialization and `HANDLING applied`. Check `build/runtime.log` and `build/lcs-runtime.log` for the ASI and SCM hashes, original script execution and any halt. The IDE probe uses `.\run.ps1 -IdeTest -Strict -Probe`. It exercises a controlled camera and placement test. Mission completion requires separate script evidence.
