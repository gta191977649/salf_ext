# LCS asset integration audit

The US PS2 SLUS-21423 package passed the file and archive checks below. Mission evidence covers specific uses, including free bomb fitting in Portland. The minigun needs a visual check.

## Installed package

From the repository root, `build/check_assets.exe --verify-lcs` reported 11,097 IMG entries, 425 files reused, zero written and 118 original script segments. The equivalent Ninja target is `ninja verify-lcs`. This checks the installed sandbox. It does not exercise first-time conversion.

An independent size and SHA-256 check against both receipts passed in `build/sandbox/update/gtalcs` and `build/sandbox/drive/update/gtalcs`. Each matched 425 entries in `.install/lcs.lst` and 39 in `.install/package.sha256`. Apply the [installer's](../src/Installer/LcsInstaller.cpp) path translation from `data/handling.tsv` to `.install/source/handling.ps2`.

For Drive, read the VER2 directories in `models/slots/gta3.img`, `models/full/world.img` and `models/lcplayer.img`. The 1,446, 3,900 and 166 entries respectively had unique names within each archive, positive lengths and valid sector ranges. For each IDE row below, resolve the model and texture names against this union. Read the first 12 bytes of each member as three little-endian unsigned integers. Require a clump (16) or texture dictionary (22), a positive payload length and a chunk that fits the member.

| Input | Observed result |
| --- | --- |
| `data/vehicles.tsv`, `data/slots/models.tsv`, `data/slots/vehicles.ide` | Source and host ID sets matched. All 87 DFF and 87 TXD references passed. The IDE lists 62 cars, 9 bikes, 8 helicopters, 5 boats, 2 planes and 1 train. |
| `data/slots/peds.ide` | 166 model and texture pairs passed. The separate script mapping has 93 ped and 57 extra rows. |
| `data/weapon.dat`, `data/full/weap.ide` | 37 action rows including unarmed. Every armed primary model resolved to one of 34 weapon bindings. All 34 model and texture pairs passed. |
| `data/full/bindings.tsv` | Using the fifth field as the deployed DFF name, all 3,696 map, 350 object and 34 weapon references passed the clump check. |

These checks cover lookup and outer chunks. Collision, handling, animation, texture content and rendering need separate checks.

## Gameplay evidence

All runs below used assisted travel. See [checkpoint instructions](lcs-validation.md) and compare both build hashes before attributing a result to another build.

* ASI `5cd5ead6dfe7`, `build/progress/lcs/runs/f04b57bb*.log`. One Drive process restored VIC3 and registered VIC4, VIC5 and VIC6 in order. The trace includes the pistol grant (17, 68 rounds), `VIC5_G6`, the three-star wanted level clearing at the respray bay and `VIC6_D4` at the crusher. Owners 100, 101 and 102 each exited with zero remaining resources. All three mission tunes completed.
* ASI `4b30fe480264`, `build/progress/lcs/runs/f3257670*.log`, VIC4 through VIC6. The engine reported 87 vehicle audio bases and 346 paint pairs for 75 models with zero unavailable. The script created source vehicles 152, 157, 158, 160 and 185. VIC5 reached `VIC5_G6` after the passenger-count branch required more than two. The trace prints output variables before the command writes them.
* VIC4 logged the vendor's `01B6` grant of pistol 17 with 68 rounds, target 6150 losing health from 125 to 5, and the phone pickup at slot 258 mapped to 20000. The script tested the vehicle colours with `03F8` before registration. VIC5 and VIC6 visited the Portland respray bay and lost their wanted levels. VIC6 then reached the crusher, `M_PASSN` and registration. All three owners logged `PAD_CLEAN remaining=0`.
* [Garage registration](../src/World/Garages.cpp) restored 18 definitions. IDs 1, 10 and 16 used native type 5 (respray). IDs 7, 9 and 17 used type 4 (remote bomb). Only the Portland shops have functional evidence here.
* ASI `83ba5eb9b038`, `build/progress/lcs/runs/6653c7fe*.log`. JDT4 accepted vehicle 8706, enabled free fitting at garage 7, tested `022D` with bomb type 3 and advanced to delivery. The script disarmed the parked vehicle with `05A0`, prompted the player to leave and accepted the detonator press. The $1,500 award, registration, zero remaining owner resources and completed tune were recorded. A separate death after parking exposed an unsupported `0627` in the hospital tutorial.
* ASI `14e6fd619726`, `build/progress/lcs/runs/8bc06da7*.log`. After the same loss, the hospital created Cabbie 5899 with driver 2313. The resident script evaluated `0627` at `0x31859`, showed `HELP31` and `HELP32` and returned control. The passenger ride reached the contact area and charged $9. JDT4 owner 100 failed and owner 101 registered for $1,500. Both owners cleaned up to zero. Paid bomb fitting, insufficient funds, the other two bomb shops and the police restart still need gameplay checks.

## Secondary weapon models

[ModelInfo.cpp](../src/Streaming/ModelInfo.cpp) parses `secondModel` into a temporary. Weapon 13 references secondary 291, and weapon 33 references 294. Model 294 exists as object 20036 (`lcm294.dff`). In the local reLCS-PS3 reference, `src/peds/Ped.cpp` creates a separate `MI_MINIGUN2` atomic for the player. The SA reference in `Entity/Ped/Ped.cpp` rotates the named `minigun2` frame in the held clump. A case-insensitive byte search of the deployed `lw290.dff` found no such name. Verify the barrel visually while firing, holstering and re-equipping. Check the secondary model for weapon 13 separately. A successful grant or pickup cannot establish either visual result.
