# Map model definitions

The development pack builds its SA IDE files from the US PS2 model records and level geometry. The installed game reads the PC archives without the ISO. The converter changes only VCS map entries. It leaves the global renderer and the model tables of other titles alone.

## PS2 data and SA flags

`tools/Assets/ide.py` reads the model type at byte 16, simple-model flags at byte 58, and type 3 on/off hours and partner ID at bytes 64, 68 and 72. A level visibility window can override the model default. The source flag word is recorded in the conversion metadata.

| Source | SA IDE flag | Meaning |
| --- | --- | --- |
| 0x0004 | 0x0001 | Wet road |
| 0x0040 or a late render pass | 0x0004 | Draw last |
| 0x0080 | 0x0008 | Additive blend |
| 0x0400 | 0x0040 | Disable depth writing |
| 0x0800 | 0x0080 | Do not receive shadows |
| 0x2000 / 0x4000 | 0x0200 / 0x0400 | Glass types 1 and 2 |
| Converter's two-sided geometry policy | 0x200000 | Disable backface culling |
| Verified standalone tree or palm family | 0x2000 / 0x4000 | SA tree or palm motion |

SA's vegetation motion is an adaptation. The name resolver checks candidate names against the PS2 model key. The converter applies sway to individual tree or palm families. It keeps groups, walls and distant cards static. The source big-building bit 0x10 selects a distance tier. Low atomic indices, no-fade, subway, unlit and legacy distance bits have no direct SA atomic equivalent. They stay in source metadata.

## Instancing and time

A geometry hash can be shared by several PS2 model IDs. The first model keeps the existing slot. Other sources receive a separate mesh, collision name and IDE entry from the other end of the free slot range. The script and existing city model numbers remain stable for this pack.

`world_index.py` keeps a detail and its LOD in the same IPL. It prefers matching windows. An explicit PS2 link with the same origin can connect two timed entries with different windows. SA checks each entry separately. This lets a near neon sign stay active after its distant counterpart has switched off. The two entries retain their original hours and distances.

## Checks

Run `ninja -j8 test` to compare the installed pack with the ISO. Launch `.\run.ps1 -DebugConsole -IdeTest` in a separate lab session. This jumps over the intro, suspends normal mission input and moves the camera and clock for 13 controlled views. After `IDE_TEST complete` appears in `build/runtime.log`, run `python -B -m tools.Validation.check_ide`. The checker also accepts a saved runtime log as its positional argument. Exit the test instance before playing normally.

The in-game test checks the relocated SA model table, native flag values, draw distances, time model types, hours and the backface flag on buildings and placement dummies. The frame log records instantiated RenderWare objects. Presence in that list alone does not prove that a particular pixel was drawn. Review the captured views for foliage and lit windows.

Reports appear under `build/ide-regression`. The model CSV lists the installed slots. The separate unbound CSV lists PS2 time records with neither an entry in the available level geometry link table nor an independent streamed model. Keep these records visible for follow-up. Do not manufacture extra placements from coincident meshes.
