#!/usr/bin/env python3
"""
Project: Haiku Terra Sound
File: run_release_lint.py
Purpose: Run the offline release lint gate with retained commands and diagnostics.
Responsibilities: Check maintained C++, Python, PowerShell and shell sources.
This file intentionally does not build native Haiku binaries or contact hardware.
"""

import argparse
import concurrent.futures
import hashlib
import json
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DRIVER = Path('haiku_overlay/src/add-ons/kernel/drivers/audio/terra_sound')
STUBS = Path('tests/lint/haiku_stubs')
COMMON_FLAGS = [
    '-std=gnu++17', '-O2', '-fsyntax-only', '-Wall', '-Wextra', '-Wpedantic',
    '-Wconversion', '-Wsign-conversion', '-Wshadow', '-Wold-style-cast',
    '-Wzero-as-null-pointer-constant', '-Wformat=2', '-Wundef', '-Wswitch-enum',
    '-Wdouble-promotion', '-Wvla', '-Wmissing-declarations', '-Woverloaded-virtual',
    '-Wnon-virtual-dtor', '-Wdate-time', '-Wcast-qual', '-Werror',
    '-Wno-unused-parameter', '-Wno-multichar', '-Wno-missing-field-initializers',
]
GCC_FLAGS = [
    '-Wcast-align=strict', '-Wformat-overflow=2', '-Wformat-truncation=2',
    '-Wduplicated-cond', '-Wduplicated-branches', '-Wlogical-op', '-Wnull-dereference',
    '-Wuseless-cast', '-Walloc-zero', '-Walloca', '-Warray-bounds=2', '-Wstringop-overflow=4',
]
CLANG_FLAGS = [
    '--target=x86_64-unknown-haiku', '-ffreestanding', '-Wcast-align',
    '-Wconditional-uninitialized', '-Wextra-semi', '-Wimplicit-fallthrough',
    '-Wcomma', '-Wloop-analysis', '-Wrange-loop-analysis',
    # Haiku has ACPI.h and acpi.h. Windows resolves our fixture case-insensitively.
    '-Wno-nonportable-include-path',
]


def executable(name, tools_root):
    found = shutil.which(name)
    if found:
        return found
    found = next(tools_root.rglob(name + '.exe'), None)
    if found is None:
        raise FileNotFoundError('Install required lint tool: ' + name)
    return str(found)


def jobs(tools_root, output):
    includes = ['-I' + str(STUBS), '-Itests/firmware_stubs', '-I' + str(DRIVER), '-isystem',
                'third_party/upstream/haiku/headers/private/audio',
                '-include', str(STUBS / 'syntax_adapter.h')]
    for compiler, extra in [('g++', GCC_FLAGS), ('clang++', CLANG_FLAGS)]:
        for source in sorted((ROOT / DRIVER).glob('*.cpp')):
            yield (compiler.replace('+', 'x') + '-' + source.stem,
                   [executable(compiler, tools_root), *COMMON_FLAGS, *extra,
                    *includes, str(source)])
        yield (compiler.replace('+', 'x') + '-speaker-sequence',
               [executable(compiler, tools_root), *COMMON_FLAGS, *extra,
                '-Itests/haiku_stubs', '-I' + str(DRIVER),
                'tests/terra_rt5650_sequence_test.cpp'])
    for source in sorted((ROOT / DRIVER).glob('*.cpp')):
        yield ('tidy-' + source.stem, [executable('clang-tidy', tools_root), '--quiet',
               '--config-file=tests/lint/clang-tidy.yaml', str(source), '--', '-std=gnu++17',
               '--target=x86_64-unknown-haiku', '-ffreestanding', '-Wno-multichar',
               '-Wno-nonportable-include-path', *includes])
    yield ('gxx-firmware-probe', [executable('g++', tools_root), *COMMON_FLAGS, *GCC_FLAGS,
                                  'tools/haiku/terra_sst_firmware_probe.cpp'])
    for source in sorted((ROOT / 'tools/haiku').glob('terra_rt5650_*.cpp')):
        yield ('gxx-probe-' + source.stem, [executable('g++', tools_root),
               *COMMON_FLAGS, *GCC_FLAGS, '-Itests/lint/userland_stubs', str(source)])
    for directory in ['haiku_overlay', 'tools/haiku']:
        for source in sorted((ROOT / directory).rglob('*.cpp')):
            adapter = 'cppcheck_kernel.h' if directory == 'haiku_overlay' else 'cppcheck_userland.h'
            # Analyze the front end with its normal headers present. Cppcheck also
            # invents configurations with header guards predefined; those remove
            # required types and make exhaustive analysis take unbounded time.
            level = 'normal' if source.name == 'TerraSound.cpp' else 'exhaustive'
            configurations = '1' if source.name == 'TerraSound.cpp' else '32'
            definitions = ['-D__GNUC__=16']
            if directory == 'haiku_overlay':
                definitions.append('-D_KERNEL_MODE=1')
            yield ('cppcheck-' + source.stem, [executable('cppcheck', tools_root),
                   '--enable=warning,style,performance,portability', '--inconclusive',
                   '--check-level=' + level, '--max-configs=' + configurations, '--std=c++17',
                   '--platform=unix64', '--library=std,posix', '--error-exitcode=1', '--xml',
                   '--inline-suppr', '--suppressions-list=tests/lint/cppcheck.suppressions',
                   *definitions,
                   '--include=' + str(STUBS / adapter), '-I' + str(STUBS),
                   '-Itests/firmware_stubs', '-I' + str(DRIVER),
                   '-Ithird_party/upstream/haiku/headers/private/audio', str(source)])
    yield ('ruff', [executable('ruff', tools_root), 'check', '--config=tests/lint/ruff.toml',
                    'scripts', 'tools/host', 'tests'])
    shell_sources = sorted(p for directory in ['scripts', 'tools']
                           for p in (ROOT / directory).rglob('*.sh'))
    yield ('shellcheck', [executable('shellcheck', tools_root), '--severity=style', '--enable=all',
                         '--exclude=SC2250', *map(str, shell_sources)])
    module = next(tools_root.rglob('PSScriptAnalyzer.psd1'), None)
    if module is None:
        raise FileNotFoundError('Install PSScriptAnalyzer under --tools-root')
    yield ('powershell', [executable('powershell', tools_root), '-NoProfile', '-NonInteractive',
                         '-File', 'tests/lint/run_powershell_lint.ps1', '-ModulePath', str(module),
                         '-ReportPath', str(output / 'powershell.json')])


def run(job, output):
    name, command = job
    started = time.monotonic()
    stdout_path = output / (name + '.stdout')
    stderr_path = output / (name + '.stderr')
    with stdout_path.open('wb') as stdout, stderr_path.open('wb') as stderr:
        try:
            result = subprocess.run(command, cwd=ROOT, stdout=stdout, stderr=stderr,
                                    timeout=600, check=False)
            code = result.returncode
        except subprocess.TimeoutExpired:
            code = 124
    # clang-tidy can return success with diagnostics. Never accept that as clean.
    diagnostic = any(re.search(r'\b(?:warning|error):', path.read_text(errors='replace'))
                     for path in [stdout_path, stderr_path])
    passed = code == 0 and not diagnostic
    print(f'{name}: {"PASS" if passed else "FAIL"} ({time.monotonic() - started:.1f}s)', flush=True)
    return {'name': name, 'command': command, 'exit_code': code, 'passed': passed}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tools-root', type=Path, default=ROOT / 'build/lint-tools')
    parser.add_argument('--output', type=Path, default=ROOT / 'out/release-lint/latest')
    parser.add_argument('--suite', default='', help='Optional job-name prefix for a focused rerun')
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    selected = [job for job in jobs(args.tools_root.resolve(), output)
                if job[0].startswith(args.suite)]
    if not selected:
        parser.error('no jobs match --suite')
    sources = sorted(p for directory in ['haiku_overlay', 'scripts', 'tools', 'tests']
                     for p in (ROOT / directory).rglob('*')
                     if p.suffix in ['.c', '.cpp', '.h', '.ps1', '.py', '.sh', '.toml', '.yaml',
                                     '.suppressions'])
    hashes = {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
              for p in sources}
    # Bounded parallelism applies to read-only tools; report writing is per job.
    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as executor:
        futures = [executor.submit(run, job, output) for job in selected]
        records = [future.result() for future in futures]
    stable = all(hashlib.sha256((ROOT / p).read_bytes()).hexdigest() == digest
                 for p, digest in hashes.items())
    versions = {}
    for command in sorted({record['command'][0] for record in records}):
        if Path(command).stem.lower() == 'powershell':
            version_args = ['-NoProfile', '-Command', '$PSVersionTable.PSVersion.ToString()']
        else:
            version_args = ['--version']
        result = subprocess.run([command, *version_args], check=True, capture_output=True,
                                text=True, timeout=30)
        versions[command] = result.stdout.strip()
    report = {'results': records, 'sources': hashes, 'tool_versions': versions,
              'sources_unchanged_during_run': stable}
    (output / 'results.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    if not stable:
        print('FAIL: sources changed during the run; rerun on stable input.', file=sys.stderr)
    return 0 if stable and all(record['passed'] for record in records) else 1


if __name__ == '__main__':
    sys.exit(main())

# end of run_release_lint.py
