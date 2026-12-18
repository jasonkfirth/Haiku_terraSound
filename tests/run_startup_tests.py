#!/usr/bin/env python3
"""
Project: Haiku Terra Sound
File: run_startup_tests.py
Purpose: Execute the driver's actual startup and open-lifetime functions offline.
Responsibilities: Extract unchanged definitions, compile a bounded kernel model,
and retain hashes that identify the tested production source.
This file intentionally does not emulate firmware execution or acoustic output.
"""

import hashlib
import json
import re
import shutil
import subprocess
from pathlib import Path

from run_r52_reference_tests import block, function


def main():
    root = Path(__file__).resolve().parents[1]
    driver = root / 'haiku_overlay/src/add-ons/kernel/drivers/audio/terra_sound'
    source = (driver / 'TerraSound.cpp').read_text(encoding='utf-8')
    output = root / 'build/tests/startup'
    output.mkdir(parents=True, exist_ok=True)
    definitions = ''
    lines = iter(source.splitlines(keepends=True))
    for line in lines:
        if re.match(r'^#define TERRA_SST_(?:TEST_PCM_|COPY_FLAG_|STATE_)', line):
            definitions += line
            continuation = line
            while continuation.endswith('\\\n'):
                continuation = next(lines)
                definitions += continuation
    for name in ['terra_sound_device', 'terra_sound_cookie']:
        definitions += block(source, 'struct ' + name + ' {', True)
    for name in ['terra_sst_pipeline_stage', 'terra_multi_buffer_setup_stage']:
        definitions += block(source, 'enum ' + name + ' {', True)
    upstream = root / 'third_party/upstream/haiku'
    revision = 'c7bb70de354d1d816785909391e86b349ae5a3b6'
    multi = subprocess.check_output(['git', '-C', str(upstream), 'show',
                                     revision + ':headers/private/audio/hmulti_audio.h'],
                                    text=True, encoding='utf-8')
    definitions += 'struct buffer_desc;\n'
    for name in ['multi_buffer_list', 'buffer_desc']:
        definitions += block(multi, 'struct ' + name + ' {', True)
    (output / 'terra_startup_definitions.inc').write_text(definitions, encoding='utf-8')
    names = ['reset_sst_dsp_for_firmware_copy', 'ensure_firmware_loaded_locked', 'terra_sound_open',
             'shutdown_playback_locked', 'terra_sound_close', 'terra_sound_free',
             'terra_multi_get_buffers', 'validate_playback_owner_locked', 'terra_multi_force_stop']
    production = ''.join(function(source, name) for name in names)
    (output / 'terra_startup_production.inc').write_text(production, encoding='utf-8')
    compiler = shutil.which('g++')
    if compiler is None:
        raise RuntimeError('g++ is required')
    command = [compiler, '-std=gnu++17', '-O2', '-Wall', '-Wextra', '-Wpedantic',
               '-Wconversion', '-Wsign-conversion', '-Wshadow', '-Wformat=2',
               '-Wold-style-cast', '-Wzero-as-null-pointer-constant', '-Werror',
               '-I' + str(root / 'tests/haiku_stubs'), '-I' + str(driver), '-I' + str(output),
               str(root / 'tests/terra_startup_fixture.cpp'),
               '-o', str(output / 'terra_startup_test.exe')]
    subprocess.run(command, check=True, timeout=60)
    result = subprocess.run([str(output / 'terra_startup_test.exe')], check=True,
                            capture_output=True, text=True, timeout=30)
    print(result.stdout, end='')
    report = {'command': command, 'functions': names, 'haiku_revision': revision,
              'driver_sha256': hashlib.sha256(source.encode()).hexdigest(),
              'extract_sha256': hashlib.sha256(production.encode()).hexdigest(),
              'output': result.stdout}
    (output / 'results.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()

# end of run_startup_tests.py
