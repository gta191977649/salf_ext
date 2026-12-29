"""Inventory the original US SCM. Run with python -m tools.Validation.opcode_audit."""
import argparse
from collections import Counter, defaultdict
import csv
from datetime import date
import hashlib
import io
import json
from pathlib import Path
import re
import struct
import subprocess

from .story import BUILD, PACK, ROOT, verify_story
from tools.Build.opcode_policy import read_policy

# These are review prompts. Other handlers may have incomplete behavior too.
REVIEW = {
    **dict.fromkeys((0x3A5, 0x442, 0x4B5, 0x4D6, 0x503, 0x506, 0x41B),
                    "Check native effects of stored state"),
    **dict.fromkeys((0x3D6, 0x3D7), "Check timing of native task approximation"),
    **dict.fromkeys((0xB7, 0xAF, 0x30A, 0x1F3), "Check ambient population against stored zone weights"),
    0xE5: "Compare vehicle pursuit with the on-foot task",
    0xD9: "Check one-shot sound IDs beyond the gate sound",
    0x368: "PS2 flags retained. Check native fear behavior during carjacking.",
    0x145: "Check garage types beyond those exercised in the opening",
    0x231: "Check native particle mapping",
    0x29F: "Check native particle mapping",
    0x4AE: "Check additional color channels",
    0x47B: "Check building identification by proximity",
}
BATCH = ["JER_A3", "PHI_A1 additions", "Other widely shared", "Other numbered", "Resident only"]
LOOKUP = ["SA name match", "Other named", "Unknown name"]
SCAN_LINE = re.compile(rb"MAIN m=(-?\d+) ip=0x([0-9a-f]+) op=([0-9a-f]+)(.*)", re.I)


def code(op):
    return f"0x{op:04X}"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def read(path):
    return path.read_text(encoding="utf-8-sig")


def descriptors(title='vcs'):
    output = subprocess.check_output([BUILD / 'scm.exe', '--title', title, 'catalog'], text=True)
    rows = {}
    for line in output.splitlines():
        code, name, arity, route = line.split('\t')
        rows[int(code, 16)] = (name, int(arity), route)
    return rows


def catalog():
    rows = descriptors()
    sizes = {op: n & 255 for op, (_, n, _) in rows.items() if n != -2}
    names = {int(line[:4], 16): line[5:].strip() for line in read(PACK / "data/opcodes.txt").splitlines()}
    if sizes.keys() != names.keys() or any(rows[k][0] != name for k, name in names.items()):
        raise ValueError("Sandbox opcode names do not match the decoder signatures")
    return names, sizes


def handlers(title='vcs'):
    """Join release bindings to actual operation implementations, excluding routing tables."""
    scripts = ROOT / "src/Scripts"
    game = ROOT / "src/Game" / title.upper()
    commands = re.findall(r"\bCOMMAND_(\w+)\s*=\s*0x([0-9a-fA-F]+)", read(game / "ScriptCommands.h"))
    enum = {name: int(number, 16) for name, number in commands}
    if len(commands) != len(set(enum.values())) or not enum:
        raise ValueError(f"Unexpected {title} command declarations")
    bindings = defaultdict(list)
    for name, operation in re.findall(r'format\.Bind\(\s*COMMAND_(\w+),\s*-?\d+,\s*eOperation::(\w+)',
                                      read(game / "ScriptFormat.cpp")):
        bindings[operation].append(name)
    result = {}
    label = re.compile(r'\bcase\s+(?:(?:scm::)?eOperation::)?(\w+)\s*:')
    special = re.compile(r'\{\s*scm::eOperation::(\w+)\s*,|(?:d|command)\.operation\s*[!=]=\s*(?:scm::eOperation::)?(\w+)')
    for file in sorted((ROOT / "src").rglob("*.cpp")):
        if file.stem in ('ScriptFormat', 'ScriptDiagnostic', 'DebugMenu'):
            continue
        source = read(file)
        if file == scripts / "Script.cpp":
            source = source.split("std::string Describe(")[0]
        if file == scripts / "ScriptCommands.cpp":
            source = re.sub(r"(?:case scm::eOperation::\w+:\s*)+(?=return m_\w+\.Process)",
                            lambda m: "\n" * m[0].count("\n"), source)
            start = source.index("bool CWorld::ProcessExtendedCommands(")
            end = source.index("void CWorld::SetPlayerControl", start)
            source = source[:start] + '\n' * source[start:end].count('\n') + source[end:]
        source = re.sub(r"/\*.*?\*/", lambda m: "\n" * m[0].count("\n"), source, flags=re.S)
        for ln, line in enumerate(source.splitlines(), 1):
            line = line.partition("//")[0]
            operations = label.findall(line)
            if file.stem in ('Game','ScriptCommands','Garages', 'Building', 'CommandsLocate', 'CommandsObject', 'CommandsVehicle'):
                operations += [a or b for a, b in special.findall(line)]
            for operation in operations:
                for symbol in bindings.get(operation, ()):
                    layer = "VM" if file == scripts / "Script.cpp" else "HOST"
                    result[enum[symbol]] = (layer, f"{file.relative_to(ROOT).as_posix()}:{ln}", symbol)
    return result, set(enum.values()) - result.keys()


def references(vcspc, sa):
    # Numeric VCS IDs are NOT SA or VCSPC low dispatch IDs. Use comment/name leads only.
    aliases = {0x47B: "get_empire_building_data", 0x47D: "get_number_of_building_data_entries",
               0x47E: "retrieve_building_data", 0x47F: "get_number_of_building_data_entries_subgroup",
               0x480: "retrieve_building_data_subgroup"}
    leads = {}
    high_commands = dict(re.findall(r"\b(\w+)\s*=\s*0x1([0-9A-Fa-f]{3})\b", read(vcspc / "Script.h")))
    for ln, line in enumerate(read(vcspc / "Script.cpp").splitlines(), 1):
        match = re.search(r"//\s*(?:%1d% = )?([a-z]\w+)\b.*%", line)
        if match and "_" in match[1]:
            leads[match[1]] = f"Script.cpp:{ln}  {match[1]}"
        case = re.search(r"case (\w+):", line)
        if case and case[1] in high_commands:
            op = int(high_commands[case[1]], 16)
            leads[op] = f"Stub only in Script.cpp:{ln}"
    for op, label in aliases.items():
        if label in leads:
            leads[op] = leads[label]
    commands = set(re.findall(r"\bCOMMAND_(\w+)\s*=\s*0x", read(sa / "Enums/eScriptCommands.h")))
    return leads, commands


def scan(lines, original):
    by = defaultdict(Counter)
    first = {}
    labels = {}
    negative = Counter()
    last = -1
    for line in lines:
        m = SCAN_LINE.fullmatch(line.rstrip(b"\r\n"))
        if not m:
            raise ValueError(f"Invalid scanner row {line[:80]!r}")
        seg, pc, raw = int(m[1]), int(m[2], 16), int(m[3], 16)
        if pc <= last or struct.unpack_from("<H", original, pc + 8)[0] != raw:
            raise ValueError(f"Instruction mismatch at {pc:#x}")
        last = pc
        op = raw & 0x7FFF
        by[seg][op] += 1
        negative[op] += raw >> 15
        first.setdefault((seg, op), pc)
        if op in (0x238, 0x33A):
            literal = re.fullmatch(rb'\s*"([a-zA-Z0-9_]+)"', m[4])
            if literal:
                labels.setdefault(seg, literal[1].decode("ascii"))
    return by, first, labels, negative


def evidence(folders, original, bindings):
    hits, runs = Counter(), Counter()
    logs = set()
    for folder in folders:
        digests = defaultdict(set)
        for line in read(folder / "hashes.txt").splitlines():
            digest, path = line.split(None, 1)
            digests[Path(path.replace("\\", "/")).name].add(digest.lower())
        log = (folder / "runtime.log").read_bytes()
        digest = sha(log)
        if digest in logs or digests["runtime.log"] != {digest} or digests["main.scm"] != {sha(original)}:
            raise ValueError(f"Duplicate or mismatched story evidence in {folder}")
        logs.add(digest)
        if digests["SALF.STORIES.asi"] != {sha((BUILD / "sandbox/scripts/SALF.STORIES.asi").read_bytes())}:
            raise ValueError(f"Story evidence recorded with a different sandbox ASI in {folder}")
        errors = verify_story(log.decode("utf-8", errors="replace").replace("\r\n", "\n"), original)
        if errors:
            raise ValueError(f"{folder} failed strict checks: {errors}")
        seen = set()
        with (folder / "opcodes.tsv").open(encoding="utf-8-sig", newline="") as tsv:
            for row in csv.DictReader(tsv, delimiter="\t"):
                op, n = int(row["opcode"], 16), int(row["hits"])
                pc = int(row["last_pc"], 16)
                if (n < 1 or op in seen or op not in bindings or bindings[op][0] != row["status"]
                        or (struct.unpack_from("<H", original, pc + 8)[0] & 0x7FFF) != op):
                    raise ValueError(f"Invalid strict trace entry for {code(op)} in {folder}")
                seen.add(op)
                hits[op] += n
                runs[op] += 1
        if not seen:
            raise ValueError(f"Empty trace in {folder}")
    return hits, runs


def batch(segments):
    if 45 in segments:
        return BATCH[0]
    if 46 in segments:
        return BATCH[1]
    if len(segments) >= 10:
        return BATCH[2]
    return BATCH[3] if segments else BATCH[4]


def audit(args):
    original = (BUILD / "disc/main.scm").read_bytes()
    names, sizes = catalog()
    bindings, unbound = handlers()
    leads, sa = references(args.vcspc, args.sa)
    data = subprocess.run([BUILD / "scm.exe", "scan", BUILD / "disc", "all"], check=True, stdout=subprocess.PIPE)
    by, first, labels, negative = scan(io.BytesIO(data.stdout), original)
    counts = Counter()
    first_pc = {}
    for (_, op), address in first.items():
        first_pc.setdefault(op, address)
    for counter in by.values():
        counts.update(counter)
    if set(by) != set(range(-1, 101)) or (counts.keys() | bindings.keys()) - names.keys():
        raise ValueError("Expected the complete VCS US script and recognized signatures")
    hits, runs = evidence(args.run, original, bindings)
    if not hits.keys() <= counts.keys():
        raise ValueError("Strict traces contain commands outside the scan")
    gaps = counts.keys() - bindings.keys()
    rules = read_policy()
    if gaps - rules.keys():
        raise ValueError(f"Missing severity review for {sorted(map(code, gaps-rules.keys()))}")
    for op, policy in rules.items():
        if policy["command"] != names[op].split()[0] or (op in gaps and policy["scope"] != "Gap"):
            raise ValueError(f"Policy name or dispatch mismatch for {code(op)}")
        if negative[op] and policy["severity"] in ("INFO", "WARNING"):
            raise ValueError(f"Negated continuation at {code(op)}")
    rows = []
    for op, description in sorted(names.items()):
        name = description.split()[0]
        segments = [i for i in by if i >= 0 and op in by[i]]
        layer, location, symbol = bindings.get(op, ("Missing", "", ""))
        pc = first_pc.get(op)
        lookup = LOOKUP[2] if name.lower().startswith("unknown") else (
            LOOKUP[0] if name.upper() in sa else LOOKUP[1])
        rows.append(dict(opcode=code(op), name=name, signature=description, sites=counts[op],
                         arity="Variable" if sizes[op] == 255 else sizes[op],
                         negated=negative[op], resident=by[-1][op], numbered=len(segments),
                         segments=", ".join(map(str, segments)), first=code(pc) if pc is not None else "",
                         layer=layer, source=location, symbol=symbol, strict=hits[op], runs=runs[op],
                         review=REVIEW.get(op, "") if layer != "Missing" else "",
                         batch=batch(segments) if op in gaps else "", lookup=lookup,
                         reference=leads.get(op, leads.get(name.lower(), "")), declared_only=op in unbound,
                         **{k: rules.get(op, {}).get(k, "") for k in (
                             "severity", "fallback", "review_status", "category", "reason", "ps2_handler", "evidence", "scope")}))
    segments, pairs = [], []
    for seg, counter in by.items():
        label = labels.get(seg, "No literal")
        missing = counter.keys() & gaps
        segments.append(dict(segment=seg, label=label, sites=sum(counter.values()), types=len(counter),
                             mapped=len(counter)-len(missing), gaps=len(missing),
                             gap_sites=sum(counter[op] for op in missing),
                             first=code(min(first[seg, op] for op in counter))))
        for op in sorted(missing, key=lambda x: (-counter[x], x)):
            pairs.append(dict(segment=seg, label=label, opcode=code(op), name=names[op].split()[0],
                              sites=counter[op], first=code(first[seg, op]), severity=rules[op]["severity"]))
    return dict(date=date.today().isoformat(), scm=sha(original), evidence=[f.name for f in args.run],
                asi=sha((BUILD / "sandbox/scripts/SALF.STORIES.asi").read_bytes()) if args.run else "",
                batches=BATCH, lookup=LOOKUP, catalog=rows, segments=segments, pairs=pairs)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", type=Path, action="append", default=[], help="Verified strict story archive")
    parser.add_argument("--out", type=Path, default=BUILD / "opcode-audit")
    parser.add_argument("--vcspc", type=Path, default=ROOT.parent / "VCSPC/VCS PC")
    parser.add_argument("--sa", type=Path, default=ROOT.parent / "gta-reversed/source/game_sa")
    args = parser.parse_args()
    report = audit(args)
    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "audit.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    for key in ("catalog", "segments", "pairs"):
        with (args.out / f"{key}.csv").open("w", newline="", encoding="utf-8-sig") as stream:
            writer = csv.DictWriter(stream, fieldnames=report[key][0].keys())
            writer.writeheader()
            writer.writerows(report[key])
    used = [r for r in report["catalog"] if r["sites"]]
    missing = [r for r in used if r["layer"] == "Missing"]
    print(f'{sum(r["sites"] for r in used)} sites, {len(used)} distinct, {len(missing)} missing, '
          f'{sum(bool(r["strict"]) for r in used)} observed in strict runs')
    for field in ("batch", "lookup"):
        print(dict(Counter(r[field] for r in missing)))


if __name__ == "__main__":
    main()
