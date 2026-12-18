#!/usr/bin/env python3
"""
Project: Haiku Terra Sound
File: run_beta6_compile.py
Purpose: Compile maintained driver sources against pinned Haiku Beta 6 headers.
Responsibilities: Preserve original header bytes and case, emit x86-64 ELF
objects with kernel options, and retain commands and source hashes.
This file intentionally does not link a deployable driver or run target tests.
"""

import hashlib
import io
import json
import re
import shutil
import subprocess
import tarfile
from pathlib import Path

from run_release_lint import COMMON_FLAGS

ROOT = Path(__file__).resolve().parents[1]
REVISION = 'c7bb70de354d1d816785909391e86b349ae5a3b6'


def main():
    compiler = shutil.which('clang++')
    if compiler is None:
        raise RuntimeError('clang++ is required')
    upstream = ROOT / 'third_party/upstream/haiku'
    output = ROOT / 'build/tests/beta6-compile'
    output.mkdir(parents=True, exist_ok=True)
    blobs = output / 'blobs'
    blobs.mkdir(exist_ok=True)
    virtual = output / 'include'
    roots = []
    headers = {}
    # A VFS overlay preserves ACPI.h versus acpi.h on Windows. Every virtual
    # header is backed by the exact bytes from git, not an edited host shim.
    archive = subprocess.check_output(['git', '-C', str(upstream), 'archive', REVISION,
                                       'headers'], timeout=60)
    with tarfile.open(fileobj=io.BytesIO(archive)) as tree:
        for member in tree:
            if not member.isfile():
                continue
            data = tree.extractfile(member).read()
            digest = hashlib.sha256(data).hexdigest()
            path = blobs / digest
            path.write_bytes(data)
            headers[member.name] = digest
            roots.append({'type': 'file', 'name': (virtual / member.name).as_posix(),
                          'external-contents': path.as_posix()})
    overlay = output / 'headers.json'
    overlay.write_text(json.dumps({'version': 0, 'case-sensitive': True,
                                  'use-external-names': False, 'roots': roots}),
                       encoding='utf-8')
    include_dirs = ['headers', 'headers/config', 'headers/posix', 'headers/os']
    # Use the standalone SDK build's private paths. Supplying extra private
    # directories here could hide a missing include path in the native script.
    build_script = (ROOT / 'tools/haiku/terra_lpe_owner_build.sh').read_text(encoding='utf-8')
    include_line = next(line for line in build_script.splitlines()
                        if line.startswith('kernel_includes='))
    include_dirs += re.findall(r'-isystem /boot/system/develop/(headers/[^\s"]+)',
                               include_line)
    include_dirs += sorted({str(Path(name).parent).replace('\\', '/')
                            for name in headers
                            if name.startswith('headers/os/') and name.count('/') == 3})
    resource = subprocess.check_output([compiler, '-print-resource-dir'],
                                       text=True, timeout=10).strip()
    includes = []
    for directory in include_dirs:
        includes += ['-isystem', (virtual / directory).as_posix()]
    includes += ['-isystem', str(Path(resource) / 'include')]
    flags = ['--target=x86_64-unknown-haiku', '-std=gnu++17', '-O2', '-nostdinc',
             '-D_KERNEL_MODE=1', '-ffreestanding', '-fPIC', '-fno-exceptions',
             '-fno-rtti', '-fno-use-cxa-atexit', '-mno-red-zone', '-fno-omit-frame-pointer',
             '-fno-semantic-interposition', '-fno-vectorize', '-fno-slp-vectorize',
             *[flag for flag in COMMON_FLAGS if flag != '-fsyntax-only'],
             '-Wcast-align', '-Wconditional-uninitialized', '-Wextra-semi',
             '-Wimplicit-fallthrough', '-Wcomma', '-Wloop-analysis',
             '-ivfsoverlay', str(overlay), *includes]
    driver = ROOT / 'haiku_overlay/src/add-ons/kernel/drivers/audio/terra_sound'
    records = []
    for source in sorted(driver.glob('*.cpp')):
        object_path = output / (source.stem + '.o')
        command = [compiler, *flags, '-c', str(source), '-o', str(object_path)]
        result = subprocess.run(command, capture_output=True, text=True, check=False, timeout=120)
        (output / (source.stem + '.log')).write_text(result.stdout + result.stderr,
                                                   encoding='utf-8')
        passed = result.returncode == 0
        object_hash = None
        if passed:
            data = object_path.read_bytes()
            # ELF64, little-endian, relocatable, AMD64. A host PE object cannot pass.
            passed = (data[:6] == b'\x7fELF\x02\x01'
                      and data[16:20] == b'\x01\x00\x3e\x00')
            object_hash = hashlib.sha256(data).hexdigest()
        records.append({'source': source.relative_to(ROOT).as_posix(),
                        'sha256': hashlib.sha256(source.read_bytes()).hexdigest(),
                        'command': command, 'passed': passed, 'object_sha256': object_hash})
        print(f'{source.name}: {"PASS" if passed else "FAIL"}', flush=True)
        if not passed:
            print(result.stderr[:6000])
    report = {'haiku_revision': REVISION, 'headers': headers, 'results': records,
              'compiler': subprocess.check_output([compiler, '--version'], text=True, timeout=10)}
    (output / 'results.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    return 0 if all(record['passed'] for record in records) else 1


if __name__ == '__main__':
    raise SystemExit(main())

# end of run_beta6_compile.py
