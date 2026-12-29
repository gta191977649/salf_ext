"""Build the debug catalog from the installed Sanny Builder VCS PS2 mode."""

import json
import re
from collections import Counter
from xml.etree import ElementTree

from tools.Assets.disc import INI, ROOT, command_table


def mode_sources(data, mode='vcs_ps2', dependencies=None):
    paths = {}
    seen = set()
    while mode:
        if mode in seen:
            raise ValueError('Circular Sanny mode inheritance')
        seen.add(mode)
        path = data / mode / 'mode.xml'
        if dependencies is not None:
            dependencies.add(path)
        node = ElementTree.parse(path).getroot()
        for key in ('opcodes', 'library'):
            value = node.findtext(key)
            if value:
                paths.setdefault(key, data / value.replace('\\', '/').removeprefix('@sb:/data/'))
        mode = node.get('extends')
    return paths['opcodes'], paths.get('library')


def story_catalog(dest, data=INI.parent.parent):
    dependencies = set()
    lines = ['#pragma once', '#include <cstdint>', 'namespace stories::scm', '{',
             '    struct tCatalogEntry { unsigned id; const char* name; int8_t arity; };']
    for mode, symbol in [('vcs_ps2', 'VcsCatalog'), ('lcs', 'LcsCatalog')]:
        ini, library = mode_sources(data, mode, dependencies)
        dependencies.add(ini)
        if mode == 'vcs_ps2':
            dependencies.add(library)
        names = command_names(data) if mode == 'vcs_ps2' else {}
        lines.append('    inline constexpr tCatalogEntry ' + symbol + '[] = {')
        for op, (arity, text) in sorted(command_table(ini, unique=True).items()):
            if not 0 <= op < 2048 or not -1 <= arity <= 106:
                raise ValueError(f'Invalid {mode} definition at {op:04X}')
            name = names.get(op, text.split()[0].upper() if text else '')
            if not re.fullmatch('[A-Z_][A-Z_0-9]*', name):
                name = f'OP_{op:04X}'
            lines.append(f'        {{0x{op:04X}, "{name}", {arity}}},')
        lines.append('    };')
    dest.parent.mkdir(exist_ok=True, parents=True)
    dest.write_text('\n'.join(lines + ['}', '']), encoding='ascii')
    dest.with_suffix('.d').write_text((dest.parent.parent / 'OpcodeCatalog.cpp').as_posix() + ': ' + ' '.join(
        p.as_posix().replace(' ', '\\ ') for p in sorted(dependencies)) + '\n', encoding='utf8')


def operator_name(code, expression):
    # Sanny prints operators without a command name. Preserve the operand type and ID.
    operation = {'=': 'ASSIGN', '+=': 'ADD', '-=': 'SUBTRACT', '*=': 'MULTIPLY',
                 '/=': 'DIVIDE', '>': 'IS_GREATER', '>=': 'IS_GREATER_OR_EQUAL',
                 '==': 'IS_EQUAL'}[expression.split()[1]]
    kind = ''
    if 7 <= code <= 14 or 0x29 <= code <= 0x30:
        kind = '_INT' if code % 2 else '_FLOAT'
    elif 0x0F <= code <= 0x1A:
        kind = '_INT' if (code - 15) % 6 < 3 else '_FLOAT'
    elif 0x1B <= code <= 0x20:
        kind = ('_INT', '_FLOAT', '_STRING')[(code - 27) // 2]
    elif code == 0x2DB:
        kind = '_INT'
    return f'{operation}{kind}_{code:04X}'


def command_names(data=INI.parent.parent):
    ini, library = mode_sources(data)
    table = command_table(ini)
    explicit = {int(c['id'], 16): c['name'].upper()
                for ext in json.loads(library.read_bytes())['extensions'] for c in ext['commands']}
    names = {}
    for op, (_, text) in table.items():
        if op in explicit:
            names[op] = explicit[op]
        elif text.startswith('%'):
            names[op] = operator_name(op, text)
        else:
            names[op] = text.split()[0].upper()
    counts = Counter(names.values())
    for op, name in names.items():
        if counts[name] > 1 and op not in explicit:
            # The garage constructor has no object argument. Other templates
            # use the same verb with a subcommand following the first operand.
            fields = table[op][1].split()
            if name in ('CHAR', 'SET_CHAR', 'GARAGE', 'SET_GARAGE', 'PEDTYPE'):
                if fields[1].startswith('%'):
                    names[op] += '_' + fields[2].upper()
            else:
                names[op] += f'_{op:04X}'
    counts = Counter(names.values())
    for op, name in names.items():
        if counts[name] > 1:
            names[op] += f'_{op:04X}'
        if not re.fullmatch(r'[A-Z_][A-Z_0-9]*', names[op]):
            raise ValueError(f'Invalid command {op:04X} {names[op]}')
    if len(set(names.values())) != len(table):
        raise ValueError('Ambiguous VCS command names')
    return names


def index(dest):
    names = command_names()
    header = (ROOT / 'src/Game/VCS/ScriptCommands.h').read_text(encoding='utf8')
    aliases = {}
    for name, number, alias in re.findall(
            r'COMMAND_(\w+) = 0x([0-9A-F]+),(?: // Runtime: (\w+))?', header):
        op = int(number, 16)
        if names[op] != name:
            raise ValueError(f'Sanny name mismatch at {number}: {names[op]} vs {name}')
        if alias:
            aliases[op] = alias
    if set(aliases.values()) & set(names.values()) or len(set(aliases.values())) != len(aliases):
        raise ValueError('Runtime alias would shadow another command')
    for file, rows in [('opcodes.txt', names), ('opcode_aliases.txt', aliases)]:
        (dest / file).write_text(''.join(f'{op:04X} {rows[op]}\n' for op in sorted(rows)), encoding='ascii')


if __name__ == '__main__':
    from argparse import ArgumentParser
    from pathlib import Path

    parser = ArgumentParser(description=__doc__)
    parser.add_argument('dest', type=Path)
    parser.add_argument('--embed', type=Path)
    args = parser.parse_args()
    index(args.dest)
    if args.embed:
        story_catalog(args.dest / 'generated/StoryCatalog.h')
        code = ['#include "Installer/OpcodeCatalog.h"', 'namespace stories::install', '{']
        for symbol, file in [('OpcodeNames', 'opcodes.txt'), ('OpcodeAliases', 'opcode_aliases.txt')]:
            literal = json.dumps((args.dest / file).read_bytes().decode('ascii'))
            code.append(f'    const std::string_view {symbol} = {literal};')
        args.embed.write_text('\n'.join(code + ['}', '']), encoding='ascii')
