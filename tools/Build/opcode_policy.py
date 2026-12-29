"""Validate the US SCM exception policy and emit data for the 32-bit ASI."""
import csv
import re
import sys
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[2] / 'src' / 'Scripts'
POLICY = SCRIPTS / 'ScriptOpcodePolicy.csv'
LEVELS = ('INFO', 'WARNING', 'ERROR', 'FATAL')


def read_policy():
    raw = (SCRIPTS.parent / 'Game/VCS/ScriptSignatures.h').read_text().split('operandCounts[] = {')[1].split('}')[0]
    arity = list(map(int, re.findall(r'\d+', raw)))
    rules = {}
    with POLICY.open(encoding='utf-8-sig', newline='') as source:
        for row in csv.DictReader(source):
            op = int(row['opcode'], 16)
            if (op in rules or not 0 <= op < len(arity) or arity[op] >= 254 or
                    int(row['arity']) != arity[op] or row['severity'] not in LEVELS or
                    row['scope'] not in ('Variant', 'Gap') or not all(row.values())):
                raise ValueError(f'Invalid or duplicate opcode policy for {op:04X}')
            if row['severity'] in ('INFO', 'WARNING'):
                if (row['review_status'] in ('Needs semantics', 'Check signature') or
                        any(flag in row['evidence'] for flag in ('Condition write', 'Output write', 'NOT at'))):
                    raise ValueError(f'Unsafe continuation at {op:04X}')
                if row['severity'] == 'INFO' and row['review_status'] != 'Verified PS2':
                    raise ValueError(f'Unverified empty handler at {op:04X}')
            rules[op] = row
    return rules


def generate(path):
    rules = read_policy()
    lines = ['// Generated from ScriptOpcodePolicy.csv. Do not edit.', '#pragma once',
             'namespace stories::scm', '{', '    constexpr auto OpcodeRules = []', '    {',
             '        std::array<tOpcodeRule, 2048> rules{};']
    for op, r in sorted(rules.items()):
        lines.append(f"        rules[0x{op:04X}] = {{eScriptSeverity::{r['severity'].title()}, {r['arity']}}};")
    lines += ['        return rules;', '    }();', '} // namespace stories::scm', '']
    path.parent.mkdir(exist_ok=True, parents=True)
    path.write_text('\n'.join(lines), encoding='utf-8')


if __name__ == '__main__':
    generate(Path(sys.argv[1]))
