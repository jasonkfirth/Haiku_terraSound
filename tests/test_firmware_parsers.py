#!/usr/bin/env python3
"""
Project: Haiku Terra Sound
File: test_firmware_parsers.py
Purpose: Check firmware parser bounds and preserve the shipped image's layout.
Responsibilities: Exercise malformed headers, modules and blocks across all host parsers.
This file intentionally does not load firmware or access the target.
"""

import importlib.util
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FW = struct.Struct('<4sIII4I')
MODULE = struct.Struct('<4sIIII')
BLOCK = struct.Struct('<IIII')


def container(payload, count=1):
    return FW.pack(b'$SST', len(payload), count, 1, 0, 0, 0, 0) + payload


def module(payload, count=1, declared_size=None):
    return MODULE.pack(b'$SST', len(payload) if declared_size is None else declared_size,
                       count, 0, 0) + payload


def load_parser(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'tools/host' / (name + '.py'))
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


PARSERS = [load_parser(name) for name in ['analyze_sst_firmware', 'analyze_sst_references',
                                        'disassemble_sst_firmware']]


class FirmwareParserTests(unittest.TestCase):
    def test_truncation_and_boundaries(self):
        cases = {
            'empty': b'',
            'short header': b'$SST',
            'short module header': container(b'\0' * 19),
            'module beyond file': container(module(b'', 0, declared_size=1)),
            'short block header': container(module(b'\0' * 15)),
            'block beyond module': container(module(BLOCK.pack(1, 8, 0, 0) + b'abcd')),
            'huge block': container(module(BLOCK.pack(1, 0xffffffff, 0, 0))),
            'huge module': container(module(b'', 0, declared_size=0xffffffff)),
            'trailing module bytes': container(module(b'x', 0)),
            'trailing file bytes': container(module(b'', 0) + b'x'),
            'wrong signature': b'FAIL' + container(module(b'', 0))[4:],
            'wrong file size': container(module(b'', 0)) + b'x',
        }
        for parser in PARSERS:
            for label, data in cases.items():
                with (self.subTest(parser=parser.__name__, case=label),
                      self.assertRaises(ValueError)):
                    list(parser.iter_blocks(data))

    def test_valid_short_and_empty_payloads(self):
        for parser in PARSERS:
            for size in [0, 1, 3, 4, 5]:
                with self.subTest(parser=parser.__name__, size=size):
                    data = container(module(BLOCK.pack(1, size, 0, 0) + b'a' * size))
                    records = list(parser.iter_blocks(data))
                    blocks = [item for item in records if item.get('kind', 'block') == 'block']
                    self.assertEqual(len(blocks), 1)
                    self.assertEqual(blocks[0]['size'], size)
                    self.assertEqual(blocks[0]['file_end'], len(data))

    def test_shipped_firmware(self):
        data = (ROOT / 'third_party/linux_firmware/intel/fw_sst_22a8.bin').read_bytes()
        layouts = []
        for parser in PARSERS:
            blocks = [item for item in parser.iter_blocks(data)
                      if item.get('kind', 'block') == 'block']
            layouts.append([(item['type'], item['size'], item['ram_offset'], item['sha256'])
                            for item in blocks])
        self.assertGreater(len(layouts[0]), 0)
        self.assertEqual(layouts[0], layouts[1])
        self.assertEqual(layouts[0], layouts[2])


class FirmwareProbeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('g++')
        if compiler is None:
            raise RuntimeError('g++ is required for the firmware probe regression')
        output = ROOT / 'build/tests/firmware'
        output.mkdir(parents=True, exist_ok=True)
        cls.binary = output / 'terra_sst_firmware_probe.exe'
        subprocess.run([compiler, '-std=gnu++17', '-O2', '-Wall', '-Wextra', '-Wpedantic',
                        '-Wconversion', '-Wsign-conversion', '-Wcast-align=strict', '-Werror',
                        str(ROOT / 'tools/haiku/terra_sst_firmware_probe.cpp'),
                        '-o', str(cls.binary)],
                       check=True, timeout=60)

    def test_cpp_container_bounds(self):
        valid = container(module(BLOCK.pack(1, 3, 0, 0) + b'abc'))
        cases = [(valid, 0), (b'', 1), (b'$SST', 1),
                 (container(module(b'', declared_size=0xffffffff)), 1),
                 (container(module(BLOCK.pack(1, 8, 0, 0) + b'abcd')), 1)]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'firmware.bin'
            for data, code in cases:
                with self.subTest(length=len(data), expected=code):
                    path.write_bytes(data)
                    result = subprocess.run([str(self.binary), str(path)], check=False,
                                            capture_output=True, timeout=10)
                    self.assertEqual(result.returncode, code, result.stderr)


if __name__ == '__main__':
    unittest.main()

# end of test_firmware_parsers.py
