# US VCS disc conversion

## Installation boundary

Select **Vice City Stories** in the game. SASR checks installed resources first.
For a clean installation, put the US PS2 ISO v1.00 (SLUS-21590) in
`update\gtavcs` or use **[ Browse ]**. The selection triggers verification
immediately and is discarded when the request ends. The ASI reads the original
disc in place. All package paths below are relative to `update\gtavcs`.

All conversion and publication runs inside `SASR.asi` on an installation thread.
The C++ classes under `src/Installer` read the original script inventory, PS2 world,
model archives, skeletons and motion banks. The build embeds the upstream name
and resource link tables. Players need no Python installation, unpacked game
assets or separate converter.

`CStoryPackage` resolves names and stages the title manifest. `CStorySlots`
reserves the host model IDs and relocates conflicts together with their IDE, IPL
and script binding references. `CWorldArchive` streams the final IMG files.
The installer finalizes collision surfaces and wheel dimensions before hashing
the staged files. Verified installations can be reused without the ISO.

Build the player archive with `ninja package`. See [installation](installation.md)
for supported discs, host versions and repair instructions.

| Input | Native output and reader |
| --- | --- |
| `MAIN.SCM` and `AMERICAN.GXT` | Original bytes in `data/main.scm` and `text/american.gxt`. The script loader checks `data/script/missions.sha256` against the original segment table. |
| `PS2/GAME.DTZ` | One validated, inflated buffer per installation. Consumers include the weather, road graph, zone, building, model, vehicle, weapon and water converters. |
| `GTA3PS2.IMG` | `.install/streams.tsv` lists sector extents and SHA-256 values. The radar converter uses the texture dictionary list to create `models/radar.img`. |
| Streamed models and textures | `models/gta3.img` and `models/gta3.dir` contain 310 DFF/TXD pairs. `.install/roster.tsv` records the source ID, type, key, texture slot, model name, conversion status, stream and collision source for 312 records. |
| Animation associations | `data/vcposes.tsv` contains 902 associations. Playback requires the corresponding clips and skeleton bindings. |
| Vehicle palette and variations | `data/carcols.dat` has PC col and car sections. The VCS reader supports all original pairs. Local RGB triples are mapped into unused slots when needed. Script choices remain separate in `data/scriptcol.dat`. |
| Traffic and population | [`data/paths/traffic.dat`](traffic.md) holds the graph, lane metadata, zone distributions, model profiles and limits. The installer keeps the existing text exports for compatibility. |
| Water level table | `data/water.dat` uses SA processed quads. The converter joins adjacent cells and extends the sea to the SA boundary only when all source edges agree. |
| Weapon and vehicle sounds | `audio/sfx/VCS` contains 369 mono PCM samples in an SA sound bank. `data/vehaudio.dat` binds the 111 vehicle records to their engine, horn and siren settings. |
| Scene and sound banks | `anim/cuts.img`, `anim/cuts.dir`, dialogue WAVs, stream files and audio indices. The native converter builds 48 actor sets and retargets motion to the generated skeletons. |
| Island and interior LVZ/IMG pairs | `models/city.img`, `data/maps` and `data/object.dat` contain streamable meshes, collision, placements, swap tables and store furniture. |
| PS2 entity, marker and script tables | The scanner reads the unmodified resident code. Shop registrations select the matching swap state and door marker. `data/maps/enex.tsv` contains paired entrances. |
| Scripted and scene objects | `models/baxter.img`, `models/story.img`, `data/objects.tsv`, `data/cutscenes.tsv`, `.install/retarget` and `text/lines.tsv` bind actors, poses, props and dialogue. |
| SA stream and animation slots | `data/default.dat`, [`data/gta.dat`](resource-loading.md), the IDE files, `data/models.tsv`, `anim/ped.ifp` and `.install/host` map disc data into SA. Host vehicle names must match the names read by SA's car colour loader. |
| Build metadata | The plugin embeds the generated debug labels and the existing SA bridge from `tools/Build/mission_pack.py`. The bridge lives under the profile in `MPACK/MPACK4/`. A conflicting pack is preserved. |

The layout references are g3DTZ's VCS PS2 `ResourceImage.cpp`, `CStreaming`,
`WaterLevel.h`, `extractWaterLevel.cpp` and `vcsnames.inc`. The US streaming
pointer is at 0x7C. Entries occupy 24 bytes and the extra directory uses 32-byte
records. The index covers 654 streamed models, 102 extras, 823 texture dictionaries,
16 collision banks and 87 animation blocks. The 23 sectors at 23064 lack a directory
binding. The installer records their digest without assigning a model ID.

The native converter checks pool occupancy and model references against g3DTZ's PS2
`Pools.h`, `Entities.h` and `extractIPLs.cpp`. The build also uses local
`mta_map_tools` and `MTA-VCS/tools` decoder modules for streams, skeletal
conversion and PC output. Only code and symbol tables from these trees are
packaged. Runtime geometry, texture and scene inputs come from the supplied
disc. SA provides the host definitions, skeleton conventions and unmatched
animation slots. See [animation coverage](architecture.md#animation-coverage).

## Recovery and mounting

`.install/core.sha256` stores the converter revision, relative names, byte counts
and content hashes. Core revision 15 covers 1,537 outputs. The full
install adds the versioned `.install/runtime.lst` and the runtime files it lists.
The installer checks content hashes and runtime archive structure at publication.
On a later launch, the menu checks the revision, inventory, lengths and file
change times against the receipt. Reloading a save in the same session can reuse
the result while the directory watch reports no changes. A metadata change
triggers another check. Use `ninja verify-installed-iso` for an explicit content audit.
Earlier revisions require a full core rebuild. Repair requires the ISO.

The US installer copies the 195 GameText glyph records from `PS2/GAME.DTZ` into
`data/fonts.dat`. The renderer pairs them with the `gametext` raster in
`models/fonts.txd`. Existing Core 15 installations with a matching receipt can add
the table and the mission audio directory in one pass using the ISO. The disc is
unnecessary after the upgrade.

`.install/mission-audio.dat` preserves the US executable's eight-byte default
sound key followed by `AUDIO/M_LOOKUP.BIN`. On a lookup miss the PS2 routine
at `0x1C66A4` retries with this key. A known sound with a missing installed file
still fails verification.

The staging directory is `.install/VCS-SLUS21590-core-15/`. Each staged file must
match its expected size and digest before it can be reused. Free space is checked for
each new file and again for the backup set. Replacement requires consent. The installer
backs up replaced files under `.backups/`, restores them on a caught publication error
and replaces the receipt last. A successful run removes empty staging directories.
The installer keeps small source tables for weather and vehicle validation. It never removes
the supplied ISO. Process termination during publication has no crash recovery journal.

`RuntimeFiles.cpp` checks the DLC references in the three load lists, the main ANP3
header, VER2 entry bounds, overlaps, names, selected member headers and the GTA3
external directory. Active model overlays have their own list under `.mods/`.
These checks establish structural consistency. The world, skeletons, material bindings
and actual gameplay require separate validation.

## Shared converter checks

Run `ninja verify-native` on a prepared sandbox with both US images and installed
reference files. The check builds fresh outputs under a temporary directory in
`build/sandbox`. It decodes VCS models and cast resources before converting
LCS in the same process. It also decodes the VCS cast in a separate process
and compares all 69 mesh and texture pairs. Each VCS actor and LCS model
gets a private RW_NULL texture dictionary so earlier names and masks cannot
affect the result.

The check compares 101 LCS files against the signed-off inventory,
counts the seven wheel assets and compares seven VCS host files and five
package tables. The table references include VCS boat profiles and radio
directories that older sandbox installs can lack. This check does not run
the in-game installer or verify animation playback.

The LCS installer checks the candidate receipt against the release digest
before publication. On failure, compare `decoder/candidate.lst` under the
private LCS staging directory to the verified `.install/lcs.lst`. A matching
file count alone is insufficient. Compare the group, relative path, size,
digest and ordering of each row. The native converter accepts the previous verified inventory for unchanged installations.

## Reproducible checks

Run these commands from the project root. The sandbox and the LLVM-MinGW
toolchain must already be configured. Ninja generates the model dictionaries from the upstream symbol lists. Allow 5 GiB of scratch space in addition
to the disc and staged game files.

```powershell
.\run.ps1 -Build -NoLaunch
.\run.ps1 -MenuTest -BackgroundTest
```

Wait for the menu to finish installation before checking the published files.

```powershell
ninja verify-installed-iso
ninja verify-ifp verify-vehicles
build/check_assets.exe --check
ninja verify-iso-core
```

`ninja install` deploys the plugin after host validation. `ninja install-iso` uses the
same full converter with an explicit development source at
`D:\ps2_game\Grand Theft Auto - Vice City Stories (USA).iso`. It leaves the image
in place and never grants automatic replacement consent. An intact installation
passes without regenerating outputs. `ninja verify-installed-iso` compares the live
sandbox to the disc read-only. The isolated test copies the original image under
its exact player filename in a temporary directory and removes the copy on exit.
It checks missing-disc instructions, cancellation, resume, offline reuse, same-size
damage, rollback, index repair and a full rebuild of an earlier core version.

`ninja verify-first-install` also runs the menu's complete runtime check in an empty
test directory. `build/check_assets.exe --check` and `ninja test` require the
complete runtime package in the sandbox. The legacy roster test uses
external development inputs in an isolated fixture. It stages attachment repairs
without publishing them as disc-derived assets.

## Model conversion

The ASI and offline converter both link `build/librw_stories.a`, built from the
local librw and librwgta storiesconv trees selected by `rwroot` in Ninja. The
converter uses a private RenderWare instance. The PC archive contains 111 vehicles,
161 pedestrian models and 38 weapons. Source wheel geometry, collision materials
and piece IDs are preserved when applicable. Vehicle behavior, skeletal animation
and rendering still require in-game verification.

`ninja build/disc_model_test.exe` builds the independent geometry sweep. Pass the US
image path to `build/disc_model_test.exe`. A second numeric model argument exports
a single checked DFF/TXD pair under `build/iso-models/`. The indexed sweep covers 309 models. The named
character stream supplies the remaining pair.

The US streaming layout follows g3DTZ `CStreaming`, `CTexListStore` and
`CVehicleModelInfo`. The executable locations below refer to `SLUS_215.90`.

- The special character request at `0x003CB9A0` uses slots starting at 15.
  The named lookup at `0x003C81B0` selects `special01` from the extra
  directory and its matching texture list (13). Both this model and ShpKpr3
  (143) use compact geometry with vertex flags `0x1C321`. SA keeps up to
  four normalized bone influences per vertex.
- TOPFUN (242) has its own mesh and textures but no resident collision pointer.
  For SA the converter uses collision from the unique matching chassis on the
  same disc, RUMPO (224). The wheel ID and the 260 bytes at offsets 84 through
  343 agree. This is an inferred collision binding. The PS2 runtime alias has
  not been established.
- FINGERS (365) has `0xAA` fill in its geometry header and no supported draw
  data. SEAMINE (369) and its texture list (316) have zero sectors. The stream
  request at `0x003C7ED8` ignores zero-length entries. These records stay in
  the roster as `no-geometry` and `no-stream` without substitute meshes.

AIRTRAIN (280) has no front seat in either
the source clump or the resident seat vector. The verification report records
this explicitly. The vehicle audit independently decodes each bound clump from
the same image and compares the original geometry with the installed model.
It also checks the four suspension anchors used by SA automobiles. The PS2
quad has embedded wheel meshes under the chassis. The converter resolves their
positions relative to the root and supplies one right-front wheel atomic for
SA to clone. Both wheel scales come from the resident vehicle record.

For the sandbox smoke run, wait for both `SMOKE end` and the number of successful
`STREAM` rows reported by `MODELS bound`. The model sweep can outlast the radio
and input sequence. Run `python -B -m tools.Validation.check_smoke` before launching
another test. Run `python -B -m tools.Validation.check_gameplay` in the same
session after the roster streams. It checks the live weapon profiles, motorcycle
handling, stereo pistol and M249 samples, idle sample and each of the 310 VCS roster
bindings. The audio probe raises SA weapon events without firing a projectile.
The full smoke checker also audits negative script object IDs, including
six special pickups. See [pickup models](elements.md#pickup-models) for
the installation upgrade and the distinction between visual and effect IDs.
This assisted run skips opening scenes and cannot verify mission completion.

For the separate save regression, run `.\run.ps1 -SaveTest reload -Strict -BackgroundTest`
and then `python -B -m tools.Validation.check_saves reload`. The pause-menu reload
must reuse the installation and restore the slot without repeating the full check.

Historical sandbox runs used a different package.
Those runs cannot certify a disc-only installation.
