# San Andreas Stories Runtime element bindings

This work connects source identities to the existing single-player adapter. The two titles share one ASI. Only the selected title places its world. Both mount the stock SA model catalog. Stock placements stay out of the selected world. Individual PS2 behavior still needs verification.

## Identity and lifetime

`CElementStore` belongs to one `CWorld`. A definition uses `(game, kind, source)`. A live binding is keyed by element kind, engine handle including its pool generation, and a slot when the owner contains multiple elements. The host model or weapon action validates a lookup. An ambiguous native ID alone cannot establish which source was spawned.

| Kind | Implemented binding | Remaining verification or work |
| --- | --- | --- |
| Vehicle | Explicit SCM and console sources, per-source handling, pool generation and restoration | Traffic, special chassis and garage round trips |
| Ped | Scripted actors, drivers and passengers | Ambient actors, skeletons and equipment |
| Player | Active actor under the session player identity | Death, respawn, control and outfit restoration in both titles |
| Weapon | Actor and inventory slot, source IDs and clips in saves | Verify per-shooter ranges, clip sizes and damage on all native firing paths |
| Pickup | Registered pickup handles and observation of SA collection events | Verify repeat collection and exact rewards with VCS geometry and SA effect IDs |
| Projectile | Scripted rockets record the launching actor or vehicle, expiry and source | Native firing paths and impact attribution after a weapon switch |
| Building | Resolve current placement by generation and reverse model binding. LCS swaps retain handles | Aggregated LCS geometry has no unique PS2 model. Verify per-placement changes |
| Dummy | Resolve mapped dummy handles and their active objects | Verify stream-out and return for the 2,337 LCS dummy placements |
| Object | Script objects and active scenery keyed to the parent dummy generation | Persistent state, collision and damage checks after streaming |

## Installation and slots

The installer writes ordinary IDE, IPL and table files. The live `data/gta.dat` selects them. For previously generated, unedited sandbox packages, run these commands from the project root with the sandbox closed.

```powershell
python -B -m tools.Installer.sa_package --upgrade-elements build/sandbox/update/gtavcs build/sandbox/update/gtalcs
python -B -m tools.Installer.model_slots build/sandbox/update/gtavcs build/sandbox/update/gtalcs
python -B -m tools.Installer.upgrade_pickups build/sandbox/update/gtavcs
python -B -m tools.Installer.vehicle_slots build/sandbox/update/gtavcs
python -B -m tools.Installer.stock_slots build/sandbox/update/gtavcs build/sandbox/update/gtalcs
python -B -m tools.Validation.check_element_slots --require-coexistence
```

Keep manual manifest changes and Mod Loader overrides separate from generated tables. The upgrades preserve the private installation receipts. Old Mod Loader copies of `handling.cfg` may lack the optional `;BOAT` rows.

The observed SALF build initializes 32,000 model pointers and occupies IDs 31815 through 31999. The adapter checks the initialization instructions and relocated table address before accepting extended packages. The converter allocates conflicting VCS Baxter objects and LCS world models in the interval 20000 through 31814. It updates only model references in the relevant lists, preserving source IDs, coordinates and archive member names. The two games reuse this interval across world restarts.

The converter uses the verified combined name table when the bundled VCS dictionary lacks a model. This matters for tree and palm flags. The slot upgrade applies missing flags only to definitions matching the installation receipt, leaving the original IDE intact. The IDE probe follows the live manifest for both the renamed world and the active Baxter archive.

### Remaining stock registrations

The [stock installer](../tools/Installer/stock_slots.py) adds only SA's missing IDE lines from the installed load list. It keeps SA's DFF and collision directory entries at their original sectors. It disambiguates world archive names, COL names, IDE and IPL references and title-scoped Mod Loader aliases together. A new installation includes this step. The standalone upgrade expects the VCS vehicle slots and the LCS revision 3 roster first. It publishes separate files and replaces the live manifest last. Back up custom overrides before upgrading.

The reference SA collision pool has 255 entries. One generic slot and 251 SA files leave three for the active title. VCS combines its 25 world COL3 groups into one IMG entry, preserving record boundaries and removing intermediate sector padding. Two auxiliary files fill the remaining slots. LCS uses one world collision entry. Adding a VCS collision archive requires repartitioning first. The strict audit checks numeric definitions, names, host DFF and COL extents, duplicate stock archive keys and this capacity limit. It does not measure streaming memory or per-object behavior.

The sandbox uses 25xxx for VCS ped registrations, 26xxx for title-specific weapon clumps, 27xxx for LCS vehicles and 28xxx for LCS peds. VCS resolves migrated office actors through the legacy slot table before requesting models or checking facial tracks. The LCS converter preserves atomic object models and provides separate weapon clumps. The engine reads the pickup action from the title-owned weapon model. Inventory bindings restore the held model after an active slot change. SA weapons keep their own model IDs and shot samples.

The [vehicle installer](../tools/Installer/vehicle_slots.py) retains SA's 212 vehicle definitions and publishes a separate VCS roster. Stable IDs use `22000 + source` for 111 vehicles. The VCS archive uses `vs<source>.dff` keys. The original host directory entries remain available to SA. `MODEL_TABLE` selects the active slots, while `VEHICLE_BASES` supplies audio lookup and legacy model aliases for VCS-specific mods. At the SA 1.0 US audio lookup the adapter translates just the index, keeping the entity ID intact. JETSKI borrows DINGHY audio.

The assisted test creates JETSKI 22233, VCS DINGHY 22247, SA DINGHY 473 and SA BAGBOXA 606 in one pool. The trailer is frozen in this offshore test. This exercises four live models. The remaining VCS vehicles have offline registration checks. The separate switch probe covers both titles and checks stock pedestrian and weapon isolation.

The ASI binds vehicle functions when a title becomes active and clears them on unmount. SA control, moving collision, attachments, camera and weapon dispatch use the active vehicle role. Model streaming, rendering and the script element keep the independent slot. The native converter prepares moving frames and collision surfaces for the forklift and bulldozer. Older vehicle archives pass through the same conversion in memory during streaming.

For a forklift check, lower the forks fully, drive under a crate and raise them. The default SA keys are Num 2 or End to lower and Num 8 or Delete to raise. Check the object position, attachment, unloading and next pickup in the original script. A successful model load alone cannot verify those interactions.

## Police vehicles and drive-by shooting

The fifth SA police streaming entry is independent of the four regional patrol cars. The runtime resolves its vehicle role against the mounted bindings and reuses the regional officer. VCS supplies a police bike. LCS keeps its own patrol car in that rotation. In both games the SA police occupant dispatch uses the vehicle role and preserves the extended streaming slot.

SA 1.0 US `CCarCtrl::CreatePoliceChase` calls `CCarAI::AddPoliceCarOccupants` before assigning the pursuit task. An unrecognized extended model used to bypass the driver branch. The pursuit setup checks both drivers and the police driver's intelligence before creating the task. If setup fails, it removes only the new pursuer and returns through the native failed-creation path.

For the driver, SA evaluates input, camera, animation, ammunition and gunfire via `CVehicle::DoDriveByShootings` and `CWeapon::FireFromCar`. Stories weapon elements supply their firing parameters. Passenger scripts use SA `TASK_DRIVE_BY` with Stories targeting and burst timing. The radio switch probe checks eight patrol crews per leg. The optional `-stories-driveby-test` argument on a VCS smoke run applies in-process left, right and fire input after the normal streaming scan and checks ammunition consumption. The probe locks its temporary car to prevent nearby pedestrians from dragging the driver out between bursts. Both are assisted component tests.

## Weapon tables and HUD

| US PS2 build | Disc resource | Pair load | Active lookup | Rows |
| --- | --- | --- | --- | --- |
| SLUS_214.23 | `CHK/PS2/GAME.DTZ` + 0xBC | 0x104834 | 0x34F2F0 | 37 |
| SLUS_215.90 | `PS2/GAME.DTZ` + 0xC0 | 0x3324F4 | 0x407120 | 40 |

Both lookups use the second pointer and a 0x70-byte stride. The LCS
decoder names this export `data/weapon_multi.dat`. The manifest selects
that file for the unchanged legacy export. An explicit replacement keeps
its own path. Nine LCS rows differ between the two tables. VCS exports
the active table directly as `data/weapon.dat`.

For VCS the ASI also publishes `.install/source/weapon-fields-v1.tsv`
from the verified disc during installation or the next load with the
disc available. It adds the secondary model at offset 100 and flags at
offset 0 without changing the nine-column export. A replacement primary
model keeps its own definition. Older packages can still load without
the supplement.

The two titles use the SA weapon and ammunition callbacks. The visible
border fits the clock and health bar edges using the mounted raster's
alpha bounds. SA still draws the text, bars and ammunition count. The LCS
weapon dictionary uses the source name in `data/full/bindings.tsv`.
VCS uses the converted icon alias in the title's own TXD. The ASI
publishes LCS `fist` and `gren_rem` from the original HUD dictionary
in `.install/source/weapon-hud-v1.txd` when the disc is available.

SA supplies native actions and animation. The weapon element records
the title, actor, inventory slot and source ID. Gang loadouts translate
both script operands into the SA gang table and restore it on unload.
Scripted pickups and NPC drops use the title's weapon model and retain
the SA pickup action. The stock SA model records remain independent.

The silenced Ingram uses the Micro Uzi action. A Stories binding
distinguishes the two weapons for visuals, HUD, ammunition and audio.
When an old save contains both an Ingram and another SMG, the selected
SMG takes priority. The player gun task scales both firing loops using
the active table's interval and carries frame overrun between shots.
Reload timing still includes SA's animation transitions.

The private `-stories-weapon-audit` probe runs with the background traffic
test in `build/sandbox/drive`. It replaces the test inventory, enables
damage protection and holds the local fire control for SMGs, assault
rifles and the belt-fed gun. After `WEAPON_AUDIT end`, run
`python -B -m tools.Validation.weapon_audit LCS D:/ps2_game` or use
`VCS` before starting another game. The CSV compares the live fields
with the original disc and checks HUD draw records against the title's
texture dictionaries. The average interval excludes reloads. The missile
is a projectile in both games. The VCS sea mine has no indexed mesh or
texture stream. Neither case counts as an inventory icon.

For an assisted check, set `STORIES_WEAPON_TEST=1` and
`STORIES_EXIT_TEST=1` and run `.\run.ps1 -Build -SwitchTest LCS -BackgroundTest`.
Check `WEAPON CHECK`, `DROP ped=` and `HUD weapon` in the sandbox host log.
The probe skips opening scenes by input, streams the supported inventory,
equips a test NPC and player, kills the test NPC and moves the player
onto its drop. The probe does not establish mission completion.

## Pickup models

Both games resolve pickup visuals and native effects through `CModelInfo`. LCS maps five source slots from its object bindings. The VCS converter resolves `INFO`, `HEALTH`, `BODYARMOUR`, `BRIBE`, `KILLFRENZY` and `PICKUPSAVE` through the disc model table. Numeric and named script references share one visual ID per source. The installer keeps them in the Baxter IMG and publishes the object table through `#STORIES OBJECTS`. The optional upgrade above extends a generated package using its local US ISO. It stages a replacement archive and lists under separate paths, then publishes `gta.dat` last. It does not add an IMG bank.

SA selects the reward using the pickup and object model indices. Both retain their native values. For each live special pickup the adapter validates the reference generation, object pool membership and effect ID. It requests the disc visual through asynchronous SA streaming, then assigns its geometry to the cloned atomic through `RpAtomicSetGeometry`. The native geometry can be visible until the visual streams. The adapter leaves shared model templates and unrelated objects alone. A stream check alone does not demonstrate that the visible instance changed or that a reward was collected.

## Vehicle dynamics and sound

The package publisher reads the local US disc for each installed title. It writes the extra handling fields to `.install/source/dynamics.tsv` and leaves the editable `data/handling.cfg` in place. The reader checks the title, handling IDs and row count. Each supplemental field takes its disc value when the live column still matches the original `.install/handling.cfg` template. A different live or Mod Loader value wins. A change to the gear count or top speed requests a fresh SA gear calculation. Explicit VCS `;BOAT` and `;JETSKI` records take precedence over the corresponding disc blocks. Existing packages without the supplemental file or a discoverable disc retain the previous CFG behavior.

| US title | Handling records | Bike family | Flight | Hull | Vehicle sound rows | PCM samples in bank |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| SLUS-21423 LCS | 81 | 7 | 6 | 3 | 87 | 370 |
| SLUS-21590 VCS | 111 | 12 | 13 | 15 | 111 | 369 |

The special blocks can overlap. Handling records and sound rows count source data. A live vehicle also needs a compatible host class. The engine keeps the type bits, animation group and SA-only flight multipliers. The adapter applies the source transmission and physical fields to private records. It restores changed pointers and matching physical values when a binding ends.

The active title selects `data/vehaudio.dat` and either `audio/sfx/lcs_vehicles` or `audio/sfx/VCS`. The audio adapter resolves the vehicle source and the specific playing voice. Shared vehicle slots require a live source binding. Each bank keeps its PCM storage across world changes while an SA channel may still hold a pointer. SA supplies the audio event timing, position, pitch modulation and unmapped layers. Headerless LCS engine recordings use estimated base rates. For a loop beyond the signed 16-bit channel limit, the adapter averages adjacent PCM pairs and scales the playback rate and loop offset in the channel copy. The original bank stays intact. The bank counts include shared effects and do not measure playback coverage.

Run `ninja verify-vehicle-profiles` with both sandbox packages and local discs available. It compares converted dynamics, settings and PCM files byte for byte, loads the stock handling templates, checks every transmission and counts the special blocks. For a live switch test, set `STORIES_ELEMENT_TEST=1`, run `.\run.ps1 -Build -SwitchTest LCS` and check the resulting PID with `python -B -m tools.Validation.check_element_pairs <pid>`. Review `DYNAMICS` and `SFX PS2` entries in the matching host log for binding and channel submission. Matching samples still need listening tests against the same disc and driving state.

### Explosion audio

The SA explosion bank occupies hardware slot 4. Its fire loop uses sound 0. Sounds 1 to 4 comprise the stereo and three positional explosion layers. The adapter preserves SA attenuation and mix timing while substituting the active title's decoded mono PCM. The VCS bank uses samples 137 to 139. LCS SDT entries 166 to 168 occupy converted slots 165 to 167 because bank zero omits headerless entry 22.

Set `STORIES_BLAST_TEST=1` for a sandbox title-switch probe. Check each leg for `BLAST TEST` types 6 and 4 and for successful `SFX PS2 slot=4` submissions in the title's bank. Check a mission explosion separately. Channel submission verifies the PCM route. It cannot establish speaker volume or an exact match to the console mix.

### PS2 collision, wheels and doors

The LCS converter publishes 87 vehicle slots. It reads 86 collision models from the disc and builds five component boxes from the render meshes of `escape`, which has no source collision model. VCS has 111 vehicle records. `TOPFUN` shares its chassis collision. Both converters translate the surface identifiers to SA values while preserving the collision pieces. Run `python -B -m tools.Validation.check_vehicle_collision` to compare the installed primitives and quantized geometry with the source records.

The final world IMG pass maps gravel, dry mud and pavement to their SA surface classes. The legacy intermediate uses SA wet mud for PS2 gravel, triggering SA sand adhesion and a stationary tire drop of 30 percent of the wheel radius. The world conversion changes only material bytes in sphere, box and face records. Shared intermediate IDs cannot recover every original PS2 surface.

For LCS road vehicles the converter measures the scaled tire mesh in its rolling plane, centers it on the source wheel attachment and writes the matching diameter to the IDE. The adapter rebuilds suspension lines after binding the title's handling. The LCS camera probe logs the signed difference between wheel center distance along the contact normal and tire radius. Inspect stationary samples separately from moving samples because the last physics contact and the rendered frame can differ.

Both PS2 games scale the wheel mesh uniformly at attachment time (`SLUS-21590` at `0x395BD0` and `SLUS-21423` at `0x2B993C`). The converted mesh includes this scale. Stock embedded car wheels use the front scale on both axles at render time. VCS checks bit `0x200` at `0x14B4F8` for 0.70 front width and bit `0x4000` at `0x148310` for 1.15 rear width. VCS bit `0x100` leaves front width unchanged. LCS uses bits `0x2000000` and `0x1000000` at `0x1366A8` and `0x13521C`. The adapter bypasses the second SA width calculation for these stock wheels. Replacement wheels, explicitly edited handling flags and suspension axle sizes keep their own paths.

### Wheel contact and steering

The native publisher reads the rubber row from the symmetric six-group adhesion table in `GAME.DTZ` (root offsets `0xAC` for LCS and `0xB0` for VCS). It adds `.install/source/tyres-v1.dat` to new and existing packages when the disc is available. Older installations without the file retain host surface values until the next publication with the matching disc. SA keeps its global surface tables. The vehicle adapter uses the mounted limits at the individual wheel and steering queries.

| Contact group | Rubber | Hard | Road | Loose | Sand | Wet |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| PS2 tyre limit | 6.0 | 3.6 | 4.5 | 3.2 | 2.0 | 2.4 |

The US PS2 wet-road routines at `0x1F3000` (LCS) and `0x36C5B8` (VCS) reduce fully wet tarmac grip by 20% and grass grip by 30%. Gravel keeps its dry grip. Sand gains 50%. The material mapping uses the final COL3 surface IDs and cannot distinguish PS2 materials merged by earlier conversion. VCS applies its 2.5 or 1.15 off-road bonus to sand and wet groups only (`0x15352C`, `0x153568`). LCS applies spring loading without the SA loose-surface bonus (`0x13BEC4`).

The car steering input approaches the signed stick target at 0.2 per time step (`0x137724` and `0x14CBBC`). SA already uses this response and the speed-dependent tarmac limit (`0x12BE78`, `0x13E2EC`). Drive axle selection reads the active transmission at SA wheel-pair calls `0x6A4EEF`, `0x6A4F1D` and `0x6A50A4`. VCS checks bit `0x20000000` for rear-first processing at `0x13E420`. SA uses `0x800000`.

Run `ninja verify-vehicle-profiles` with both US discs mounted. For the private two-title probe set `STORIES_TYRE_TEST=1` and launch with `-stories-probe -stories-strict -stories-debug -stories-trace-only -stories-switch=5 -stories-from-vcs=1 -stories-background-test`. The probe samples rendered wheel matrices and calls the SA axle solver on test cars with controlled ground contacts, forward speed and steering angle. It reports drive impulses and contact ratios in `host.log`. This assisted test does not establish mission completion or a full driving trajectory.

The PS2 engine smoke origin follows the right headlight, bonnet state and forward speed (`SLUS-21590` at `0x140B28` and `SLUS-21423` at `0x12EB50`). LCS model 155 uses the rear engine position from that routine. The adapter updates each car's overheat effect after SA creates it and preserves explicit engine dummies. SA reads the exhaust position and double exhaust flag directly from the mounted model and handling data.

The Stories vehicle pipes use mirrored local lamp positions and skip missing coronas. Both games use the rear pair for white reverse lights (`SLUS-21590` at `0x1462B0` and `0x147268`, `SLUS-21423` at `0x133650` and `0x134580`). SA 1.0 US checks the left lamp twice, so the right rear query at `0x6E1D56` uses damage index 2 on Stories cars. The SA PC vehicle pipe retains its own lamp behavior.

Use `STORIES_RIG_TEST=1` in a vehicle rig probe to compare `RIG SCALE` axes and `RIG POINT` positions against the disc. Check `RIG SMOKE` at bonnet states 0, 2 and 4. The `RIG LAMP` modes cover headlights, tail lights, braking, daytime reverse, nighttime reverse and SA PC daytime reverse in that order. For a twin lamp test, `RIG REAR` damage values 0, 16, 64 and 80 should produce active masks 3, 2, 1 and 0 in the Stories pipes.

LCS uses 26 placed door models and 27 door instances. The package registers their IDE entries and object response so SA can attach the dynamic doors to garages. For vehicle doors, `.install/source/doors.tsv` supplies the title's model classes. The audio adapter selects the corresponding open and close samples for the SA door event. An accepted channel submission verifies sound selection and routing only.

For a new ISO installation, the ASI calls `CPackageLocator::Stage` during publication. Its native collision converter reads the disc's model table and writes the vehicle COL3 records. The bundled `StoriesInstaller.exe` assembles clumps and archives. The ASI then converts the world material bytes, measures the LCS car wheels and seals the final hashes before publication. Ship both binaries together. Existing verified installations can reuse their receipts. No external conversion command is required for a fresh install.

For an isolated ISO test, run `build/check_assets.exe --publish-package LCS` and the corresponding VCS command from a private test root with a clean `build/sandbox`. The test invokes the same native installation and publication code as the ASI. Use `python -B -m tools.Validation.check_vehicle_collision --host <sandbox>` for read-only comparison against the discs.

To exercise model streaming, creation, door events and garage association, set `STORIES_RIG_TEST=1`, `STORIES_VEHICLE_TEST=1` and `STORIES_ELEMENT_TEST=1` together for the switch test above. The LCS train and ferry use [dedicated route controllers](traffic.md#lcs-rail-and-ferry-service) and are excluded from ordinary vehicle creation.

## Watercraft

The converter checks the US VCS disc identity and GAME.DTZ digest. For Boat and JetSki chassis it reads the centre of mass and immersion from general handling, then eight scalar values and two padded resistance vectors from the boat profile. It emits fourteen float32 values in a `;BOAT` comment. SA ignores that line. Stories assigns a private boat profile while retaining the native engine ID and restores the previous pointers on teardown. Chassis code 2 means JetSki in VCS and Train in LCS.

[CBoat](../src/Entities/Boat.h) wraps each compatible native boat. The model store releases its instance when the SA pool generation changes. On a world switch it restores the previous handling pointer and any unchanged physical values. Both hull contact and script boat classification query the same native boat type. Rider input only affects boats with the JetSki chassis and a lean profile.

The JetSki-specific record at vehicle model offset `0x48` supplies three lean gains. SLUS-21590 function `0x19C200` selects runtime type 2 and copies the record. `0x19F728` filters the pad axes and `0x1A3150` derives the centre of mass. The adapter uses SA's local driver axes and timestep, and resets the offsets on dismount. NPC rider behavior and controller timing still require measurement.

The six PS2 suspension values go into the corresponding SA handling columns, with a zero for SA high-speed compression. Boat drag, damping and lateral response use this record. The JetSki adapter adds low-speed support and bow lift to SA buoyancy using force and torque at the current water surface. These are calibrated approximations. The adapter does not set the hull height or pitch. Travel distance controls the two native wake and splash emitters.

[BoatRider](../src/Entities/BoatRider.cpp) checks the swimming player, seat, lock, range, speed, orientation and live vehicle identity on the enter action. SA normally expects a pedestrian on the hull. The adapter seats the swimmer through the engine command and plays the PS2 boarding motion on that driver. Four extra seat-relative clips in the derived `vcposes.ifp` preserve the original tracks and support either side. The ride and turn layers use the VCS bikes group. Slow exits play the dismount before returning the button to SA. Fast bailouts remain native. PS2 timing, contact with the bars, impacts, NPC movement and wave response still need matched reference captures.

### Foreground JetSki check

Run the following commands from the project root. Wait for `RIDE end` in `build/runtime.log` before running the checker.

```powershell
ninja -j 6 install
./run.ps1 -JetSkiTest -Strict
python -B -m tools.Validation.check_boat
```

The test uses the scene skip control, moves the player offshore and drives the test pad. It checks swim approach from the right, steering, acceleration, braking, return to swimming and re-entry from the left. The checker compares the deployed binary hash, vehicle identities, handling values, paint indices, animation times, driver state and samples of hull height and forward direction. Inspect the captured frames in `build/sandbox/probe` for rider placement and spray. Use `--modded` only with a VCS override changing the first `;BOAT` value for source 233 to 1.0625. This test gives no mission credit.

## Assisted checks

```powershell
ninja -j 4 test headers
ninja -j 4 install
$env:STORIES_ELEMENT_TEST = '1'
try { .\run.ps1 -SwitchTest LCS }
finally { Remove-Item Env:STORIES_ELEMENT_TEST }
```

Wait for `STORIES TEST end`. Pass the returned process ID to `python -B -m tools.Validation.check_element_pairs <pid>`. The probe also warps a test NPC into and out of the first vehicle, checks the driver pointer and releases the actor. It streams all six VCS and five LCS pickup atomics. Use `--modded` with test handling overrides that set VCS JETSKI thrust to 1.0625 and LCS BELLYUP mass to 3501. The checker requires DINGHY thrust 0.66 and MRWONGS mass 3500 in both runs. The switch driver uses synthetic input and spawns test vehicles. Record it separately from strict unassisted script execution, mission completion and the eighteen functional acceptance checks.

At each leg the probe writes the engine's model keys to a PID- and leg-specific TSV in build. The checker compares every active IDE slot and key, accounting for the player key and empty dynamic special, cutscene and clothing slots. It also checks a stock and Stories vehicle, ped, weapon, pickup, object and projectile pair, the active player binding and the mapped world pools. The native SA gun and the Stories gun use the same action with independent models. The projectile test removes the two test rockets before impact. These checks do not exercise every registered model, every placement or natural rewards.

The assisted switch on ASI `56ce1edd2bbc` loaded BELLYUP and MRWONGS as models 27170 and 27171. All 2,337 active LCS dummies had source mappings. The damage probe called `CObject::ObjectDamage` on isolated clones. Source 609 switched its damaged flag and source 536 lost visibility and collision. The probe released both handles. Natural impacts and persistence after streaming still need verification.

## Registration and interaction evidence

The assisted VCS to LCS to VCS switch on ASI `8f4dae564cfb` checked 14,832 SA registrations on every leg. VCS added 5,503 registrations and LCS added 6,021. The active world includes many map models, so these counts exceed the number of vehicles, pedestrians and weapons. The stock and title-specific pistols, pickups, objects and rockets occupied distinct instances. Both test drivers entered and exited by warp. The LCS sample identified all 2,337 active dummies and 549 of 5,649 buildings. A VCS smoke run on that build streamed all 310 roster models and observed the motorcycle idle, pistol and M249 samples. No mission credit was assigned.

This establishes registration and sampled interaction. It does not establish a source identity for every aggregated building or a complete implementation of every special vehicle, combat behavior and save transition.

## Historical functional evidence

The following observations are from sandbox ASI `de48abfd05ee`. The two switch runs used the native menu with synthetic input. The VCS smoke run skipped three scenes. The save probe moved the player to the pickup and exit. These are assisted checks. The table tracks separate per-game observations. Each row still needs the corresponding interaction in both games for acceptance.

| Kind | VCS observation | LCS observation | Pending interaction |
| --- | --- | --- | --- |
| Vehicle | 233 and 247 retained separate boat profiles and released their handles | 170 and 171 retained separate masses under a replacement | Recycle the same pool slot and reject its old generation |
| Ped | Test actor 8 entered and exited JETSKI by warp | Test actor 1 entered and exited BELLYUP by warp | Natural boarding, dismount and animation transitions |
| Player | Grounded movement, weapon 19 and armour 35 after restore | INTRO and HOMSWET ended naturally. A 780 ms input probe moved the grounded player 2.83 units | Drive, dismount and regain control after recycling |
| Weapon | Eleven live profiles and two weapon sound events checked | No equivalent firing test yet | Distinguish inventory sources sharing one SA weapon action |
| Pickup | Six atomics loaded. HEALTH and PICKUPSAVE geometry attached. The save icon regenerated after cancel | Five atomics loaded. HEALTH geometry attached | Collect a launcher and verify ammo and respawn |
| Projectile | No impact measurement yet | No impact measurement yet | Switch weapons in flight and verify ownership and damage |
| Building | 8,738 of 8,832 active pool entries had source mappings | 136 of 2,357 active entries had source mappings | Change one placement independently and stream it back |
| Dummy | 1,968 of 1,977 active entries had source mappings | No active dummy was observed | Follow a dummy into a physical object and back |
| Object | No mapped placement among 21 active objects at the sample | 31 of 32 active objects had source mappings | Test collision and damage state after streaming |

Pool counts describe one sample. They include engine objects and aggregated geometry. They do not measure the number of supported PS2 definitions. The independent VCS IDE test covered 5,121 definitions and 13 camera and time combinations, including 254 time models. Twelve further PS2 time records had no level link or streaming sectors.
