#!/usr/bin/env python3
"""
Project: Haiku Terra Sound
File: run_r52_codec_sequence_tests.py
Purpose: Compare speaker power transitions with the pinned Linux implementation.
Responsibilities: Extract original callbacks, controls and the DAPM sequencer,
record their provenance, and compile them alongside the production codec tests.
This file intentionally does not simulate the full Linux graph or analog hardware.
"""

import hashlib
import json
import re
import shutil
import subprocess
from pathlib import Path

from run_r52_reference_tests import block


def function(source, name):
    """Keep the original function body and declaration, including bool returns."""
    match = re.search(r'(?m)^(?:static\s+)?(?:int|void|bool)\s+'
                      + re.escape(name) + r'\(', source)
    if match is None:
        raise ValueError('function not found: ' + name)
    return block(source, source[match.start():source.index('(', match.start()) + 1])


def macro(source, name):
    match = re.search(r'(?m)^#define ' + re.escape(name) + r'(?:\(|\s)', source)
    if match is None:
        raise ValueError('macro not found: ' + name)
    end = source.index('\n', match.start())
    while source[end - 1] == '\\':
        end = source.index('\n', end + 1)
    return source[match.start():end + 1]


def invocation(source, name):
    """Extract a widget declaration, including nested ARRAY_SIZE calls."""
    match = re.search(r'SND_SOC_DAPM_\w+\("' + re.escape(name) + r'"', source)
    if match is None:
        raise ValueError('widget not found: ' + name)
    end = source.index('(', match.start()) + 1
    depth = 1
    while depth:
        depth += (source[end] == '(') - (source[end] == ')')
        end += 1
    return source[match.start():end]


def main():
    root = Path(__file__).resolve().parents[1]
    linux = root / 'third_party/linux_audio/chromeos-r52-kernel'
    pinned = '72862e82e8292ef7a71217fa974779a1289d1391'
    revision = subprocess.check_output(['git', '-C', str(linux), 'rev-parse', 'HEAD'],
                                       text=True, encoding='utf-8').strip()
    if revision != pinned:
        raise RuntimeError('R52 reference revision changed')
    paths = ['sound/soc/codecs/rt5645.c', 'sound/soc/codecs/rt5645.h',
             'include/sound/rt5645.h', 'include/sound/soc-dapm.h',
             'include/sound/soc.h', 'sound/soc/soc-dapm.c', 'sound/soc/soc-ops.c']
    # Read git blobs: the checkout is sparse and does not contain the core files.
    sources = [subprocess.check_output(['git', '-C', str(linux), 'show', pinned + ':' + p],
                                      text=True, encoding='utf-8') for p in paths]
    codec, registers, platform, dapm_header, soc_header, dapm, ops = sources
    output = root / 'build/tests/r52-codec-sequence'
    output.mkdir(parents=True, exist_ok=True)
    definitions = registers.replace('#include <sound/rt5645.h>', platform)
    definitions += block(dapm_header, 'enum snd_soc_dapm_type {', True)
    definitions += block(soc_header, 'enum snd_soc_bias_level {', True)
    definitions += block(soc_header, 'struct soc_mixer_control {', True)
    for name in ('SND_SOC_DAPM_PRE_PMU', 'SND_SOC_DAPM_POST_PMU',
                 'SND_SOC_DAPM_PRE_PMD', 'SND_SOC_DAPM_POST_PMD',
                 'SND_SOC_DAPM_WILL_PMU', 'SND_SOC_DAPM_WILL_PMD',
                 'SND_SOC_DAPM_STREAM_START', 'SND_SOC_DAPM_STREAM_STOP',
                 'SND_SOC_DAPM_INIT_REG_VAL', 'SND_SOC_DAPM_SUPPLY',
                 'SND_SOC_DAPM_SUPPLY_S', 'SND_SOC_DAPM_DAC',
                 'SND_SOC_DAPM_MIXER', 'SND_SOC_DAPM_SWITCH',
                 'SND_SOC_DAPM_PGA_S', 'SND_SOC_DAPM_POST'):
        definitions += macro(dapm_header, name)
    definitions += macro(dapm_header, 'SND_SOC_NOPM')
    (output / 'r52_codec_definitions.h').write_text(definitions, encoding='utf-8')

    core = block(codec, 'static const struct reg_default rt5650_reg[]', True)
    core += function(ops, 'snd_soc_put_volsw')
    for name in ('rt5645_spk_put_volsw', 'rt5645_rcclock_work',
                 'rt5645_set_bias_level', 'rt5645_validate_hweq',
                 'rt5645_enable_hweq', 'rt5645_spk_event', 'rt5650_hp_event'):
        core += function(codec, name)
    core += block(dapm, 'static int dapm_up_seq[]', True)
    core += block(dapm, 'static int dapm_down_seq[]', True)
    for name in ('dapm_kcontrol_data_alloc', 'dapm_kcontrol_set_value',
                 'dapm_seq_compare', 'dapm_seq_insert', 'dapm_seq_check_event',
                 'dapm_seq_run_coalesced', 'dapm_seq_run',
                 'dapm_pre_sequence_async', 'dapm_post_sequence_async'):
        if name == 'dapm_seq_compare':
            # Linux casts context pointers to unsigned long. Windows is LLP64;
            # this branch is unreachable in our single-codec-context scenario.
            core += '#pragma GCC diagnostic push\n'
            core += '#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"\n'
        core += function(dapm, name)
        if name == 'dapm_seq_compare':
            core += '#pragma GCC diagnostic pop\n'
    for marker in ('static const struct snd_kcontrol_new rt5645_dac_l_mix[]',
                   'static const struct snd_kcontrol_new rt5645_dac_r_mix[]'):
        core += block(codec, marker, True)
    for name in ('spk_l_vol_control', 'spk_r_vol_control'):
        match = re.search(r'static const struct snd_kcontrol_new ' + name + r'\s*=.*?;',
                          codec, flags=re.S)
        if match is None:
            raise ValueError('control not found: ' + name)
        core += match[0] + '\n'
    # Keep the RT5650 graph distinction explicit. Analog DAC2 can consume DAC1
    # through the stereo mixer, independently of the IF2/mono digital muxes.
    selected_routes = (
        '{ "A DAC2 L Mux", "Stereo DAC Mixer", "Stereo DAC MIXL"}',
        '{ "A DAC2 R Mux", "Stereo DAC Mixer", "Stereo DAC MIXR"}',
        '{ "Stereo DAC MIXL", "DAC L1 Switch", "DAC1 MIXL" }',
        '{ "Stereo DAC MIXR", "DAC R1 Switch", "DAC1 MIXR" }',
        '{ "DAC L2", NULL, "A DAC2 L Mux" }',
        '{ "DAC R2", NULL, "A DAC2 R Mux" }',
        '{ "SPK MIXL", "DAC L2 Switch", "DAC L2" }',
        '{ "SPK MIXR", "DAC R2 Switch", "DAC R2" }')
    for route in selected_routes:
        if route not in codec:
            raise ValueError('RT5650 dual-DAC route not found: ' + route)
    # Mixer controls use original metadata; discovery of powered widgets is
    # still supplied by the scenario, not a full Linux graph traversal.
    for name in ('rt5645_spk_l_mix', 'rt5645_spk_r_mix'):
        core += block(codec, 'static const struct snd_kcontrol_new ' + name + '[]', True)
    core += 'static const struct snd_soc_dapm_widget speaker_widgets[] = {\n'
    names = ('LDO2', 'JD Power', 'Mic Det Power', 'PLL1', 'I2S1',
             'I2S1 ASRC', 'DAC STO ASRC', 'dac stereo1 filter', 'DAC L1', 'DAC R1',
             'DAC L2', 'DAC R2',
             'SPK MIXL', 'SPK MIXR', 'SPKVOL L', 'SPKVOL R', 'SPK amp', 'DAPM_POST')
    core += ',\n'.join(invocation(codec, name) for name in names) + '\n};\n'
    (output / 'r52_codec_sequence_core.h').write_text(core, encoding='utf-8')
    driver = root / 'haiku_overlay/src/add-ons/kernel/drivers/audio/terra_sound'
    provenance = {'revision': revision, 'selected_routes': selected_routes, 'git_blobs': {
        path: hashlib.sha256(source.encode()).hexdigest()
        for path, source in zip(paths, sources, strict=True)}}
    inputs = [Path(__file__), root / 'tests/r52_codec_sequence_fixture.c',
              root / 'tests/terra_rt5650_sequence_test.cpp',
              root / 'tests/terra_rt5650_codec_test.cpp', driver / 'TerraRt5650Codec.cpp',
              driver / 'TerraRt5650Codec.h']
    provenance['test_inputs'] = {
        str(p.relative_to(root)): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}
    (output / 'source-sha256.json').write_text(json.dumps(provenance, indent=2) + '\n',
                                              encoding='utf-8')
    cc, cxx = shutil.which('gcc'), shutil.which('g++')
    if not cc or not cxx:
        raise RuntimeError('gcc and g++ are required')
    # Keep upstream extracts unchanged. The first two exceptions accommodate Linux
    # callback signatures and debug-only variables; signed loop bounds are upstream.
    cflags = ['-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
              '-Wno-unused-but-set-variable', '-Wno-sign-compare']
    obj = output / 'r52_codec_sequence.o'
    subprocess.run([cc, '-std=gnu11', *cflags, '-I' + str(output), '-c',
                    str(root / 'tests/r52_codec_sequence_fixture.c'), '-o', str(obj)],
                   check=True, timeout=60)
    strict = ['-O2', '-Wall', '-Wextra', '-Wpedantic', '-Wconversion', '-Wsign-conversion',
              '-Wshadow', '-Wcast-align=strict', '-Wold-style-cast',
              '-Wzero-as-null-pointer-constant', '-Wformat=2', '-Wformat-overflow=2',
              '-Wformat-truncation=2', '-Wduplicated-cond', '-Wduplicated-branches',
              '-Wlogical-op', '-Wnull-dereference', '-Wuseless-cast', '-Werror']
    binary = output / 'terra_rt5650_sequence_test.exe'
    subprocess.run([cxx, '-std=gnu++17', *strict, '-I' + str(driver),
                    '-I' + str(root / 'tests/haiku_stubs'),
                    str(root / 'tests/terra_rt5650_sequence_test.cpp'),
                    str(driver / 'TerraRt5650Codec.cpp'), str(obj), '-o', str(binary)],
                   check=True, timeout=60)
    subprocess.run([str(binary)], check=True, timeout=10)


if __name__ == '__main__':
    main()

# end of run_r52_codec_sequence_tests.py
