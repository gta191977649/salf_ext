# VCS opcode audit

The tracker measures the US PS2 script that ships with the local installation. The unit of work is a distinct VCS command ID. A site is one physical instruction in the SCM. Repeated calls and negated conditions do not create new work items.

## Baseline on 2026-12-28

| Scope | IDs | Handler found | Missing | Sites | Sites without a handler |
| --- | ---: | ---: | ---: | ---: | ---: |
| Whole SCM | 1,033 | 513 | 520 | 252,208 | 8,437 |
| Resident | 637 | 423 | 214 | 29,095 | 930 |
| Numbered sections | 876 | 429 | 447 | 223,113 | 7,507 |

The resident and numbered sections share 141 missing IDs. Another 73 occur only in resident code and 306 only in numbered sections. The catalog also has 280 unused signatures, including 250 with no handler. They are outside the current 520-item queue.

Two archived strict runs together exercised 416 of the 513 mapped IDs. These runs used test assistance for movement and vehicle entry. A hit records execution, without certifying fidelity or all argument combinations. Another 97 handlers have no hit in those runs. The 20 manually selected review prompts overlap both groups.

## Failure-path review on 2026-12-30

The US script uses 1,033 distinct IDs. The static audit found bindings for 1,025. All 28 remaining sites are in the resident program. The original 101 numbered segments have no direct missing IDs. Shared code can still depend on a missing operation. See [failure validation](story-validation.md#failure-paths-and-retry-evidence) for the inventory and runtime checks.

| IDs | Remaining evidence needed |
| --- | --- |
| `039F`, `03F0` | Resolve why the retail functions return immediately while the instruction signatures include an operand. |
| `03A0`, `0415`, `0416`, `041F`, `0420` | The retail handlers only collect inputs. They remain visible as missing under the existing policy. |
| `044B` | Identify the consumer of the global written by the retail handler at `0x3340E0`. |

The restart adapter captures the inventory immediately before SA applies a death or arrest penalty. It preserves source IDs for weapons sharing an SA action. `054E` reads the pending count. Only `052F` streams the models and gives the weapons back. An ambiguous source without a binding must fail explicitly. A successful capture alone cannot certify a purchase.

The native `CDarkel` counter drives `012F` and `0130`. The gang override uses population weights, so actual SA spawns and target eligibility still need live tests. `04F1` applies the full object transform to the slide vector. `0209` retains the retail text flag without inventing a width. `054A` maps the original font index to an SA font. Visual equivalence, collision timing and all weapon variants need separate verification.

## Working with the tracker

- **Summary** separates static coverage from manual progress. Its two work tables group the same backlog by batch and by lookup route. Do not add their totals.
- **Gaps** contains one row per missing ID. Edit Status, Owner and Notes. The allowed states are Not started, In progress, Blocked and Done. Done lowers the open count immediately. A fresh scan determines whether a handler now exists.
- **Handlers** identifies a C++ binding and shows distinct runs and total executions. Check the implementation, input types, compare flags, output values, native effects, cleanup and save behavior before closing a task.
- **Segments** lists resident code as -1 and numbered sections 0 through 100. A label is the first literal thread or mission text key. No literal means the scanner could not recover such a key. Numbered sections include initialization and side activities.
- **BySegment** lists one row per section and missing ID. Filter by label or segment for the full direct list. An ID has a single work batch even if it occurs in several sections. Use the first IP to locate an example. File offsets equal IP plus eight bytes.
- **Unused** holds valid decoder signatures absent from this SCM.

### Suggested order

1. Start with the 32 direct gaps in segment 45 (`JER_A3`). The widest reach comes from `0052`, `0051`, `0118`, `0119` and `007F`. Inspect `03DE`, `0433` and `0557` early because their labels do not establish the behavior.
2. Segment 46 (`PHI_A1`) has 12 direct gaps. Six are shared with the preceding batch. Its six additions are `009E`, `01B3`, `031C`, `0334`, `04B6` and `04B7`.
3. The remaining batches cover 78 IDs in at least ten numbered sections, 331 other numbered IDs and 73 resident-only IDs. Change priorities when a strict run exposes a blocker.

These batches estimate scope in distinct IDs. A direct gap may sit on an unused path. Shared resident routines can introduce additional blockers. The scan cannot predict playability, hours of work or a completion date.

## Rebuild

Use the project root. The offline scanner reads `build/disc/main.scm` and checks the supported size and SHA-256 before decoding. The audit also reads the installed opcode labels, VCS signatures and source, VCSPC `Script.cpp` and `Script.h`, and the SA command enum. Use `--vcspc` and `--sa` to override the default sibling source directories.

```powershell
ninja scm
python -B -m tools.Validation.opcode_audit --run build/story-strict-pair-013326 --run build/story-strict-repeat-013551
ninja test
```

Use new strict archives when the sandbox ASI changes. Omit both `--run` arguments to make a static report without runtime evidence. Each archive must have `hashes.txt`, `runtime.log` and `opcodes.tsv`. The verifier checks the recorded SCM, ASI and log digests, strict story criteria, handler layer and last instruction address. It rejects duplicate runtime logs. The archived TSVs provide per-ID counts and have no separate recorded digest.

Generated data goes to `build/opcode-audit` as `audit.json`, `catalog.csv`, `segments.csv` and `pairs.csv`. For Excel export use Node with `@oai/artifact-tool` available in the module search path of the copied builder. In the prepared workspace `build/opcode-audit/xlsx/node_modules` points to the installed dependency bundle. The code uses no macros.

```powershell
$work = 'build/opcode-audit'
New-Item -ItemType Directory -Force -Path "$work/xlsx" | Out-Null
Copy-Item -LiteralPath tools/Validation/opcode_workbook.mjs -Destination "$work/xlsx" -Force
node "$work/xlsx/opcode_workbook.mjs" "$work/audit.json" "$work/next.xlsx"
```

To carry forward annotations, append a previous workbook path as the last argument. Use a new output filename each time. The builder matches outstanding rows by opcode even after sorting and leaves the previous file intact. When an ID gains a handler, the old workbook retains its task history. The exporter checks summary totals, reopens the file and tests a status change in memory.

## Interpretation and checks

`scm.exe scan build/disc all` follows the three initial GOTO instructions over the data tables, then walks the resident body and all 101 sections with the runtime decoder. The ordinary body scan starts at the entry after those tables and reports 252,205 instructions. The inventory checks every raw opcode at its original IP and clears bit 15 when counting IDs.

The source scan recognizes VCS case labels, location command maps and direct garage dispatch. It excludes router-only labels. A binding can be partial, unreachable or limited to certain inputs. When adding a new dispatch form, extend `handlers()` and its test. Declarations without a recognized binding are marked `declared_only` in the machine-readable catalog.

The SA lookup compares the first label token with an SA enum name. Similar names can have different operand layouts. VCSPC leads point to selected matching source comments, empire data routines and the high-range placeholder cases in the local snapshot. Recheck these hints when updating the reference. For example, the current VCSPC cases for `0347` and `03DE` only consume arguments. Keep the runtime's strict stop in place until the actual effects are implemented and tested.
