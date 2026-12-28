"""Offline checks for the US VCS opcode inventory."""
from collections import Counter
import io
import re
import struct
import subprocess
import unittest

from tools.Validation.opcode_audit import BUILD, BATCH, batch, catalog, handlers, scan
from tools.Build.opcode_policy import read_policy


class OpcodeAudit(unittest.TestCase):
    def test_numeric_object_selection(self):
        from tools.Assets.script_assets import referenced_models
        lines = [b"MAIN m=-1 ip=0x1 op=02e2 @4=0 7000",
                 b"MAIN m=-1 ip=0x2 op=0026",
                 b"MAIN m=-1 ip=0x3 op=02e2 @4=0 7001",
                 b"MAIN m=-1 ip=0x4 op=02e2 @4=0 7002",
                 b"MAIN m=-1 ip=0x5 op=02e2 @5=0 7003",
                 b"MAIN m=-1 ip=0x6 op=01aa @4=0",
                 b"MAIN m=3 ip=0x7 op=02e2 $8=0 8001",
                 b"MAIN m=3 ip=0x8 op=02e2 $9=0 8002",
                 b"MAIN m=3 ip=0x9 op=0092 $8=0",
                 b"MAIN m=4 ip=0xa op=02e2 $8=0 8003"]
        self.assertEqual(referenced_models(lines), {7001, 7002, 8001, 8002})

    def test_models_forwarded_to_table_builders(self):
        from tools.Assets.script_assets import referenced_models
        lines = [b"MAIN m=-1 ip=0x1 op=02e2 @0=0 7413",
                 b"MAIN m=-1 ip=0x2 op=037b 70652 3 @0=0 20 50 1",
                 b"MAIN m=-1 ip=0x3 op=02e2 @1=0 7414",
                 b"MAIN m=-1 ip=0x4 op=0026",
                 b"MAIN m=-1 ip=0x5 op=037b 70652 4 @1=0 26 55 1"]
        self.assertEqual(referenced_models(lines), {7413})
        self.assertEqual(referenced_models(lines, {7413}), set())

    def test_negation_is_not_a_new_command(self):
        blob = bytes(8) + struct.pack("<HH", 0x807F, 0x7F)
        text = b"MAIN m=-1 ip=0x0 op=807f\r\nMAIN m=1 ip=0x2 op=007f\n"
        by, first, _, negated = scan(io.BytesIO(text), blob)
        self.assertEqual(by[-1] + by[1], {0x7F: 2})
        self.assertEqual(negated[0x7F], 1)
        self.assertEqual(first[1, 0x7F], 2)

    def test_reject_inconsistent_scan(self):
        with self.assertRaisesRegex(ValueError, "mismatch"):
            scan([b"MAIN m=1 ip=0x0 op=0012"], bytes(10))
        with self.assertRaisesRegex(ValueError, "Invalid scanner"):
            scan([b"truncated"], bytes(10))

    def test_unique_batch(self):
        self.assertEqual(batch([45, 46]), BATCH[0])
        self.assertEqual(batch([46] + list(range(15))), BATCH[1])
        self.assertEqual(batch(list(range(10))), BATCH[2])
        self.assertEqual(batch([10]), BATCH[3])
        self.assertEqual(batch([]), BATCH[4])

    def test_dispatch_forms(self):
        found, _ = handlers()
        self.assertEqual(found[0x2][0], "VM")
        for op in range(0x31, 0x35):
            self.assertEqual(found[op][0], "VM")
            self.assertNotIn(op, read_policy())
        self.assertIn("Garages.cpp:", found[0x145][1])
        self.assertIn("ScriptCommands.cpp:", found[0x33A][1])
        self.assertIn("CommandsLocate.cpp:", found[0x83][1])
        for op in (0x21D, 0x356, 0x417, 0x418):
            self.assertIn("Audio.cpp:", found[op][1])

    def test_extended_dispatch_routes(self):
        scripts = BUILD.parent / "src/Scripts"
        dispatcher = (scripts / "ScriptCommands.cpp").read_text(encoding="utf-8")
        for module in ("Object", "Ped", "Vehicle", "Mission", "Camera"):
            source = (scripts / f"Commands{module}.cpp").read_text(encoding="utf-8")
            cases = set(re.findall(r"^        case (COMMAND_\w+):", source, re.M))
            route = dispatcher.split(f"return Process{module}Commands(t, d);")
            self.assertEqual(len(route), 2, module)
            routed = set(re.findall(r"case (COMMAND_\w+):", route[0].rsplit("return ", 1)[-1]))
            self.assertTrue(cases, module)
            self.assertFalse(cases - routed, (module, cases - routed))

    def test_sanny_names(self):
        from tools.Assets.media import command_names
        names, _ = catalog()
        self.assertEqual(names, command_names())
        self.assertEqual(len(names), len(set(names.values())))
        self.assertEqual(names[0x4], "SET_VAR_INT")
        self.assertEqual(names[0x474], "IS_HELP_MESSAGE_BEING_DISPLAYED")
        self.assertEqual(names[0x37B], "ARGS_037B")
        self.assertEqual(names[0x377], "GET_PAD_STATE")
        for op, (_, _, symbol) in handlers()[0].items():
            self.assertEqual(symbol, names[op])
        for op, row in read_policy().items():
            self.assertEqual(row["command"], names[op])

    def test_us_inventory(self):
        original = (BUILD / "disc/main.scm").read_bytes()
        result = subprocess.run([BUILD / "scm.exe", "scan", BUILD / "disc", "all"],
                                capture_output=True, check=True, timeout=30)
        by, first, labels, negative = scan(io.BytesIO(result.stdout), original)
        combined = Counter()
        for counts in by.values():
            combined.update(counts)
        self.assertEqual(set(by), set(range(-1, 101)))
        self.assertEqual(first[-1, 2], 0)
        self.assertEqual(sum(combined.values()), 252208)
        self.assertEqual(len(combined), 1033)
        self.assertEqual(sum(negative.values()), 5040)
        self.assertEqual((labels[7], labels[44], labels[45], labels[46]),
                         ("JER_A1", "JER_A2", "JER_A3", "PHI_A1"))
        self.assertLessEqual(combined.keys(), catalog()[0].keys())
        story = (7, 44, 45, 46, 47, 48, 49)
        self.assertEqual([labels[i] for i in story],
                         ['JER_A1', 'JER_A2', 'JER_A3', 'PHI_A1', 'PHI_A2', 'PHI_A3', 'PHI_A4'])
        commands = set().union(*(by[i] for i in story))
        self.assertEqual(len(commands), 465)
        self.assertFalse(commands - handlers()[0].keys())

        # The final Phil contact also depends on the five Marty segments.
        story += tuple(range(50, 55))
        route = set().union(*(by[i] for i in story))
        self.assertEqual(len(route), 506)
        self.assertFalse(route - handlers()[0].keys())

        # Mission segments omit shared PS2 functions. Trace constant calls
        # and both arms of branches, stopping at unconditional exits.
        transfers = {0x2, 0x21, 0x22, 0x24, 0x25, 0x79, 0x1BA, 0x37A, 0x37B}
        terminal = {0x2, 0x23, 0x26, 0x5E, 0x5F}
        resident, pending = {}, []
        workers = {}
        for line in result.stdout.splitlines():
            tokens = line.split()
            segment = int(tokens[1][2:])
            if segment != -1 and segment not in story:
                continue
            pc, op = int(tokens[2][3:], 16), int(tokens[3][3:], 16) & 0x7FFF
            target = int(tokens[4]) if op in transfers and tokens[4].isdigit() else None
            if segment == -1:
                resident[pc] = op, target
                if op == 0x238 and tokens[4] in (
                        b'"AMMUNAT"', b'"SHOPMON"', b'"ZONEMO"', b'"SAFEHOU"', b'"GLOBMON"'):
                    workers[tokens[4]] = pc
            elif target:
                pending.append(target)
        following = dict(zip(resident, list(resident)[1:]))
        def walk(starts):
            visited, queue = set(), list(starts)
            while queue:
                pc = queue.pop()
                if pc in visited:
                    continue
                visited.add(pc)
                op, target = resident[pc]
                if target:
                    queue.append(target)
                if op not in terminal and pc in following:
                    queue.append(following[pc])
            self.assertFalse({resident[pc][0] for pc in visited} - handlers()[0].keys())
            return visited

        visited = walk(pending)
        self.assertEqual(len(visited), 5049)

        # These workers are scheduled independently. Their instructions do not
        # appear in the direct mission call graph during shopping or saving.
        self.assertEqual(len(workers), 5)
        self.assertEqual(len(walk(workers.values())), 6185)

        # A bound animation opcode can still fail for an unavailable group
        # or clip. Check all constant animation operands in these segments.
        poses = (BUILD / "sandbox/update/gtavcs/data/vcposes.tsv").read_text().splitlines()
        groups = {int(row.split()[1]): int(row.split()[0]) for row in poses}
        dynamic = set()
        for row in result.stdout.splitlines():
            tokens = row.split()
            op = int(tokens[3][3:], 16) & 0x7FFF
            if op not in (0x414, 0x4B4, 0x485, 0x528):
                continue
            segment = int(tokens[1][2:])
            pc = int(tokens[2][3:], 16)
            if segment not in story and not (segment == -1 and pc in visited):
                continue
            grouped = op in (0x414, 0x4B4)
            clip = tokens[6 if grouped else 5]
            if not clip.isdigit():
                dynamic.add((segment, pc, int(tokens[5]) if grouped else None))
            elif grouped:
                self.assertEqual(groups.get(int(clip)), int(tokens[5]), row)
            else:
                self.assertIn(int(clip), groups, row)
        # This function uses the original association selected at runtime.
        self.assertEqual(dynamic, {(-1, 0x11BEB, 67)})
        rules = read_policy()
        bound = handlers()[0]
        self.assertEqual(rules[0x356]['scope'], 'Variant')
        gaps = combined.keys() - bound.keys()
        self.assertEqual(gaps - rules.keys(), set())
        for op in gaps:
            self.assertEqual(rules[op]['scope'], 'Gap')
            if negative[op]:
                self.assertNotIn(rules[op]['severity'], ('INFO', 'WARNING'))
        for op, row in rules.items():
            if row['scope'] == 'Variant':
                self.assertEqual(bound[op][0], 'HOST')
        for op, severity in ((0x41f, 'INFO'), (0x205, 'WARNING'), (0x24e, 'WARNING'), (0x356, 'WARNING'),
                             (0x3f0, 'ERROR'), (0x118, 'FATAL'), (0x402, 'FATAL'), (0x1ad, 'FATAL')):
            self.assertEqual(rules[op]['severity'], severity)
