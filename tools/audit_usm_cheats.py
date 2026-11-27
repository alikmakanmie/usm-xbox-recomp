#!/usr/bin/env python3
"""Read-only checks of candidate USM cheat names/tables in the matching XBE.

Finding a name or table is NOT runtime verification or permission to expose a cheat.
This tool never opens a save, writes guest memory, or changes generated code.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct


def audit(path):
    image = path.read_bytes()
    if image[:4] != b'XBEH':
        raise ValueError('Not an XBE image')

    def u32(offset):
        return struct.unpack_from('<I', image, offset)[0]

    base = u32(0x104)
    sections = []
    for index in range(u32(0x11c)):
        header = u32(0x120) - base + index * 56
        va, size, raw, raw_size = struct.unpack_from('<4I', image, header + 4)
        sections.append((va, size, raw, raw_size))

    def read(va, length):
        for start, size, raw, raw_size in sections:
            delta = va - start
            if 0 <= delta and delta + length <= min(size, raw_size):
                return image[raw + delta:raw + delta + length]
        raise ValueError(f'Address 0x{va:08X} is not file-backed')

    def string(va):
        value = bytearray()
        for offset in range(128):
            char = read(va + offset, 1)
            if char == b'\0':
                return value.decode('ascii')
            value.extend(char)
        raise ValueError('Unterminated string')

    def pointer(va):
        return struct.unpack('<I', read(va, 4))[0]

    expected = ['arachno_man_costume', 'peter_parker_costume', 'peter_hooded_costume',
                'ultimate_spiderman', 'usm_blacksuit_costume', 'usm_wrestling_costume']
    costumes = [string(pointer(0x4c1b5c + index * 4)) for index in range(6)]
    if costumes != expected:
        raise ValueError(f'Costume table differs from audited image: {costumes!r}')
    names = {'0x004C134C': string(pointer(0x4c134c)),
             '0x004C100C': string(pointer(0x4c100c))}
    if names != {'0x004C134C': 'GOD_MODE', '0x004C100C': 'UNLOCK_ALL_UNLOCKABLES'}:
        raise ValueError(f'Developer option table differs: {names!r}')
    return {'xbe_sha1': hashlib.sha1(image).hexdigest(), 'developer_options': names,
            'costume_table': '0x004C1B5C', 'costumes': dict(enumerate(costumes)),
            'runtime_verified_cheats': [],
            'warning': 'Static mapping only; gameplay, Venom and mission safety remain unverified.'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--xbe', type=Path, default=Path(__file__).resolve().parents[1] / 'assets/default.xbe')
    args = parser.parse_args()
    print(json.dumps(audit(args.xbe), indent=2))


if __name__ == '__main__':
    main()
