#!/usr/bin/env python3
"""
Project: Haiku Terra Sound
File: run_r52_reference_tests.py
Purpose: Compare production command bytes and DAC ASRC dependencies with R52.
Responsibilities: Compile unmodified source extracts and verify their provenance,
including PCM allocation, routing, gains, SSP setup and codec clock selection.
This file intentionally does not simulate Linux DAPM or validate DSP execution.
"""

import hashlib
import json
import re
import shutil
import subprocess
from pathlib import Path


def block(source, marker, declaration=False):
    """Extract a complete definition, ignoring braces inside comments/strings."""
    start = source.index(marker)
    masked = re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"',
                    lambda match: ' ' * len(match[0]), source, flags=re.S)
    opening = masked.index('{', start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (masked[end] == '{') - (masked[end] == '}')
        end += 1
    if declaration:
        end = source.index(';', end) + 1
    return source[start:end] + '\n'


def function(source, name):
    match = re.search(r'(?m)^(?:static\s+)?(?:int|void|uint16|status_t)\s+'
                      + re.escape(name) + r'\(', source)
    if match is None:
        raise ValueError('function definition not found: ' + name)
    return block(source, source[match.start():source.index('(', match.start()) + 1])


def main():
    root = Path(__file__).resolve().parents[1]
    linux = root / 'third_party/linux_audio/chromeos-r52-kernel'
    pinned = '72862e82e8292ef7a71217fa974779a1289d1391'
    revision = subprocess.check_output(['git', '-C', str(linux), 'rev-parse', 'HEAD'],
                                       text=True, encoding='utf-8').strip()
    if revision != pinned:
        raise RuntimeError('R52 reference revision changed')
    paths = ['sound/soc/intel/atom/sst-atom-controls.c',
             'sound/soc/intel/atom/sst-atom-controls.h',
             'sound/soc/codecs/rl6231.c', 'sound/soc/codecs/rl6231.h',
             'include/sound/soc-dai.h', 'include/sound/soc-dapm.h',
             'sound/soc/codecs/rt5645.c', 'sound/soc/codecs/rt5645.h',
             'include/sound/rt5645.h', 'sound/soc/intel/atom/sst-mfld-dsp.h',
             'sound/soc/intel/atom/sst/sst_stream.c',
             'sound/soc/intel/atom/sst-mfld-platform-pcm.c',
             'sound/soc/intel/atom/sst/sst_drv_interface.c']
    subprocess.run(['git', '-C', str(linux), 'diff', '--quiet', 'HEAD', '--', *paths],
                   check=True)
    (controls, header, pll, pll_header, dai_header, dapm_header, codec, codec_header,
     platform_header, dsp_header, streams, platform_pcm, interface) = [
        (linux / path).read_text(encoding='utf-8') for path in paths]
    kernel_header = subprocess.check_output(['git', '-C', str(linux), 'show',
                                             pinned + ':include/linux/kernel.h'],
                                            text=True, encoding='utf-8')
    driver = root / 'haiku_overlay/src/add-ons/kernel/drivers/audio/terra_sound'
    production = (driver / 'TerraSound.cpp').read_text(encoding='utf-8')
    output = root / 'build/tests/r52-reference'
    output.mkdir(parents=True, exist_ok=True)
    preamble = r'''
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef uint16_t __u16;
typedef uint32_t __u32;
typedef int16_t s16;
typedef unsigned int uint;
typedef intptr_t ssize_t;
#define __packed __attribute__((packed))
#define BIT(n) (1U << (n))
#define dev_dbg(...) ((void)0)
#define dev_err(...) ((void)0)
#define dev_info(...) ((void)0)
#define dev_warn(...) ((void)0)
#define pr_debug(...) ((void)0)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
'''
    reference = preamble + kernel_header[kernel_header.index('#define abs(x)'):
                                         kernel_header.index('#define abs64(x)')]
    reference += header[header.index('enum {'):header.index('\nenum {\n\tSST_PROBE_EXTRACTOR')]
    reference += block(header, 'struct sst_ssp_config {', True)
    reference += block(header, 'struct sst_gain_value {', True)
    reference += next(line for line in header.splitlines()
                      if line.startswith('#define SST_GAIN_MIN_VALUE')) + '\n'
    reference += '\n'.join(line for line in dai_header.splitlines()
                           if line.startswith('#define SND_SOC_DAIFMT_')) + '\n'
    reference += dapm_header[dapm_header.index('#define SND_SOC_DAPM_PRE_PMU'):
                             dapm_header.index('/* regulator widget flags */')]
    reference += r'''
struct sst_data { struct sst_cmd_sba_hw_set_ssp ssp_cmd; };
struct snd_soc_dai { struct sst_data* data; };
struct snd_soc_component { struct sst_data* data; };
struct snd_soc_codec { u16 registers[256]; };
struct snd_soc_jack;
struct snd_soc_dapm_context {
    struct snd_soc_component* component;
    struct snd_soc_codec* codec;
};
struct soc_mixer_control { unsigned shift; };
struct snd_kcontrol { void* private_value; unsigned value; };
struct sst_ids { u16 task_id; u16 location_id; };
struct snd_soc_dapm_widget {
    const char* name;
    struct snd_soc_dapm_context* dapm;
    void* priv;
    unsigned num_kcontrols;
    struct snd_kcontrol** kcontrols;
    bool power;
    unsigned reg, shift;
};
static struct snd_soc_component* snd_soc_dapm_to_component(struct snd_soc_dapm_context* d)
{ return d->component; }
static struct sst_data* snd_soc_component_get_drvdata(struct snd_soc_component* c)
{ return c->data; }
static struct snd_soc_codec* snd_soc_dapm_to_codec(struct snd_soc_dapm_context* d)
{ return d->codec; }
static unsigned snd_soc_read(struct snd_soc_codec* c, unsigned reg)
{ return c->registers[reg]; }
static unsigned dapm_kcontrol_get_value(struct snd_kcontrol* k)
{ return k->value; }
/* Parameters are checked separately by the gain payload tests. */
static int sst_send_pipe_module_params(struct snd_soc_dapm_widget* w, struct snd_kcontrol* k)
{ return 0; }
static struct sst_data* snd_soc_dai_get_drvdata(struct snd_soc_dai* dai)
{ return dai->data; }
static unsigned char captured[128];
static unsigned captured_length, captured_message, captured_task;
static int sst_fill_and_send_cmd_unlocked(struct sst_data* drv,
    u8 message, u8 blocked, u8 task, u8 pipe, void* data, u16 length)
{
    if (length > sizeof(captured)) return -EINVAL;
    memcpy(captured, data, length);
    captured_length = length; captured_message = message; captured_task = task;
    return 0;
}
#define sst_fill_and_send_cmd sst_fill_and_send_cmd_unlocked
'''
    for marker in ('static u8 sst_ssp_tx_map[', 'static u8 sst_ssp_rx_map[',
                   'static const struct sst_ssp_config sst_ssp_configs =',
                   'static const uint swm_mixer_input_ids['):
        reference += block(controls, marker, True)
    for name in ('sst_get_frame_sync_polarity', 'sst_get_ssp_mode',
                 'sst_fill_ssp_config', 'sst_fill_ssp_defaults', 'send_ssp_cmd',
                 'sst_send_slot_map', 'sst_send_gain_cmd', 'fill_swm_input',
                 'sst_swm_mixer_event', 'sst_set_media_path'):
        reference += function(controls, name)
    reference += codec_header.replace('#include <sound/rt5645.h>', platform_header)
    reference += function(codec, 'is_using_asrc')
    # Keep the ASRC widget register/shift declarations independent of Haiku masks.
    reference += r'''
#define SND_SOC_DAPM_SUPPLY_S(n, seq, r, s, inv, event, flags) \
    { .name = n, .reg = r, .shift = s }
static struct snd_soc_dapm_widget dac_asrc[] = {
'''
    asrc_widgets = re.findall(r'SND_SOC_DAPM_SUPPLY_S\("DAC (?:STO|MONO [LR]) ASRC"'
                              r'[^)]*\)', codec)
    if len(asrc_widgets) != 3:
        raise RuntimeError('R52 DAC ASRC widget declarations changed')
    reference += ',\n'.join(asrc_widgets) + '\n};\n'
    reference += r'''
unsigned r52_required_dac_asrc(unsigned asrc2, unsigned filters)
{
    struct snd_soc_codec codec = {0};
    struct snd_soc_dapm_context dapm = { .codec = &codec };
    unsigned result = 0;
    codec.registers[RT5645_ASRC_2] = asrc2;
    for (unsigned i = 0; i < ARRAY_SIZE(dac_asrc); i++) {
        struct snd_soc_dapm_widget w = dac_asrc[i];
        w.dapm = &dapm;
        if ((filters & BIT(i)) && is_using_asrc(&w, NULL))
            result |= BIT(w.shift);
    }
    return result;
}
'''
    reference += r'''
int r52_command(int kind, int argument, void* result, size_t capacity,
    unsigned* message, unsigned* task)
{
    struct sst_data context = {0};
    struct snd_soc_dai dai = {&context};
    /* Terra UCM: all three gain controls are 0 dB, 50 ms, unmuted. */
    struct sst_gain_value gain = {50, 0, 0, false};
    const u16 paths[] = {SST_PATH_INDEX_CODEC_OUT0, SST_PATH_INDEX_PCM0_IN,
        SST_PATH_INDEX_MEDIA1_IN};
    const u16 tasks[] = {SST_TASK_SBA, SST_TASK_SBA, SST_TASK_MMX};
    int status;
    if (kind == 0) {
        sst_fill_ssp_defaults(&dai);
        /* cht_bsw_rt5645.c backend DAI format. */
        status = sst_fill_ssp_config(&dai, SND_SOC_DAIFMT_DSP_B
            | SND_SOC_DAIFMT_IB_NF | SND_SOC_DAIFMT_CBS_CFS);
        if (status) return status;
        status = send_ssp_cmd(&dai, "ssp2-port", argument != 0);
    } else if (kind == 1) {
        status = sst_send_slot_map(&context);
    } else if (kind == 2 && argument >= 0 && argument < 3) {
        status = sst_send_gain_cmd(&context, &gain, tasks[argument],
            paths[argument], SST_MODULE_ID_GAIN_CELL, 0);
    } else if ((kind == 3 || kind == 4) && argument >= 0 && argument < 4) {
        const bool enabled = (argument & 1) != 0;
        const bool codec_side = argument >= 2;
        struct snd_soc_component component = {&context};
        struct snd_soc_dapm_context dapm = { .component = &component };
        struct sst_ids ids = {
            codec_side ? SST_TASK_SBA : SST_TASK_MMX,
            codec_side ? SST_SWM_OUT_CODEC0 : SST_SWM_OUT_MEDIA0
        };
        struct soc_mixer_control control = {
            codec_side ? SST_IP_PCM0 : SST_IP_MEDIA1
        };
        struct snd_kcontrol kcontrol = {&control, 1};
        struct snd_kcontrol* kcontrols[] = {&kcontrol};
        struct snd_soc_dapm_widget widget = {
            .dapm = &dapm, .priv = &ids, .num_kcontrols = 1,
            .kcontrols = kcontrols
        };
        if (kind == 3) {
            status = sst_swm_mixer_event(&widget, NULL,
                enabled ? SND_SOC_DAPM_PRE_PMU : SND_SOC_DAPM_POST_PMD);
        } else {
            if (codec_side) ids.location_id = SST_SWM_IN_PCM0;
            status = sst_set_media_path(&widget, NULL,
                enabled ? SND_SOC_DAPM_PRE_PMU : SND_SOC_DAPM_POST_PMD);
        }
    } else return -EINVAL;
    if (status || capacity < captured_length) return -EINVAL;
    memcpy(result, captured, captured_length);
    *message = captured_message; *task = captured_task;
    return (int)captured_length;
}
struct regmap;
'''
    reference += dsp_header[dsp_header.index('enum ipc_ia_msg_id {'):
                            dsp_header.index('struct ipc_dsp_hdr {')]
    reference += dsp_header[dsp_header.index('struct snd_sst_tstamp {'):
                            dsp_header.index('/* Drop response */')]
    reference += next(line for line in dsp_header.splitlines()
                      if line.startswith('#define IPC_IA_ALLOC_STREAM_MRFLD')) + '\n'
    reference += r'''
/* Only the PCM-runtime accessors and driver bookkeeping are substituted.
   The Linux frontend and allocation constructors below are unmodified. */
typedef size_t snd_pcm_uframes_t;
struct snd_pcm_runtime { unsigned channels, sample_bits, rate; size_t period_size, buffer_size; };
struct snd_pcm_substream { struct snd_pcm_runtime* runtime; struct { void* area; } dma_buffer; };
static ssize_t samples_to_bytes(struct snd_pcm_runtime* r, size_t count)
{ return count * r->sample_bits / 8; }
static ssize_t snd_pcm_lib_buffer_bytes(struct snd_pcm_substream* s)
{ return samples_to_bytes(s->runtime, s->runtime->buffer_size * s->runtime->channels); }
#define virt_to_phys(pointer) ((uintptr_t)(pointer))
struct stream_info { unsigned pipe_id, task_id, num_ch, status; };
struct intel_sst_drv {
    struct { bool lpe_viewpt_rqd; u32 mailbox_start; } info;
    u32 tstamp, mailbox_add;
    struct stream_info streams[2];
};
#define BUG_ON(condition) do { if (condition) abort(); } while (0)
#define STREAM_UN_INIT 0
static struct stream_info* get_stream_info(struct intel_sst_drv* d, unsigned id)
{ return id < ARRAY_SIZE(d->streams) ? &d->streams[id] : NULL; }
static void sst_init_stream(struct stream_info* s, unsigned codec, unsigned id,
    unsigned operation, unsigned slot) {}
static int sst_free_stream(struct intel_sst_drv* d, unsigned id) { return 0; }
#define kfree free
static int sst_prepare_and_post_msg(struct intel_sst_drv* d, unsigned task,
    unsigned message, unsigned command, unsigned pipe, unsigned length,
    void* payload, void* response, bool large, bool blocked, bool fill_dsp, bool reply)
{
    if (command != IPC_IA_ALLOC_STREAM_MRFLD
        || pipe != SST_PATH_INDEX_MEDIA1_IN >> SST_PATH_ID_SHIFT) return -EINVAL;
    return sst_fill_and_send_cmd(NULL, message, blocked, task, pipe, payload, length);
}
'''
    reference += function(platform_pcm, 'sst_fill_pcm_params')
    reference += function(platform_pcm, 'sst_fill_alloc_params')
    reference += function(interface, 'sst_get_num_channel')
    reference += function(streams, 'sst_alloc_stream_mrfld')
    reference += r'''
int r52_alloc(unsigned address, unsigned timestamp, void* result, size_t capacity)
{
    struct snd_pcm_runtime runtime = {2, 16, 48000, 240, 960};
    struct snd_pcm_substream substream = {&runtime, {(void*)(uintptr_t)address}};
    struct snd_sst_params params = {0};
    struct intel_sst_drv context = {0};
    sst_fill_pcm_params(&substream, &params.sparams);
    sst_fill_alloc_params(&substream, &params.aparams);
    params.codec = SST_CODEC_TYPE_PCM;
    params.stream_id = 1;
    params.device_type = SST_PATH_INDEX_MEDIA1_IN >> SST_PATH_ID_SHIFT;
    params.task = SST_TASK_MMX;
    context.info.lpe_viewpt_rqd = true;
    context.info.mailbox_start = timestamp - sizeof(struct snd_sst_tstamp);
    if (sst_alloc_stream_mrfld(&context, &params) != 1 || capacity < captured_length)
        return -EINVAL;
    memcpy(result, captured, captured_length);
    return captured_length;
}
'''
    reference += pll_header + function(pll, 'rl6231_pll_calc')
    reference += function(pll, 'rl6231_get_clk_info')
    reference += r'''
int r52_pll(int* coefficients)
{
    struct rl6231_pll_code code;
    int status = rl6231_pll_calc(19200000, 24576000, &code);
    if (status) return status;
    coefficients[0] = code.m_code; coefficients[1] = code.n_code;
    coefficients[2] = code.k_code; coefficients[3] = code.m_bp;
    return rl6231_get_clk_info(24576000, 48000);
}
'''
    (output / 'r52_reference.c').write_text(reference, encoding='utf-8')
    extracted = '#pragma pack(push, 1)\n'
    for name in ('terra_sst_sba_header', 'terra_sst_sba_hw_set_ssp',
                 'terra_sst_gain_cell', 'terra_sst_set_gain', 'terra_sst_ssp_slot_map',
                 'terra_sst_ipc_dsp_header', 'terra_sst_swm_input_id',
                 'terra_sst_sba_set_swm', 'terra_sst_sba_set_media_path',
                 'terra_sst_address_info', 'terra_sst_alloc_mrfld'):
        extracted += block(production, 'struct ' + name + ' {', True)
    extracted += '#pragma pack(pop)\n'
    for name in ('encode_sst_ssp_slot_mode', 'fill_sst_ssp_command',
                 'post_sst_ssp_slot_map_ipc', 'post_sst_gain_ipc', 'fill_sst_dsp_header',
                 'fill_sst_swm_command', 'post_sst_media_path_ipc',
                 'write_uint32_le', 'fill_sst_pcm_codec_params', 'fill_sst_alloc_stream_params'):
        extracted += function(production, name)
    (output / 'terra_wire_core.h').write_text(extracted, encoding='utf-8')
    provenance = {path: hashlib.sha256((linux / path).read_bytes()).hexdigest()
                  for path in paths}
    provenance['TerraSound.cpp'] = hashlib.sha256(
        (driver / 'TerraSound.cpp').read_bytes()).hexdigest()
    provenance['git:include/linux/kernel.h'] = hashlib.sha256(kernel_header.encode()).hexdigest()
    (output / 'source-sha256.json').write_text(json.dumps(provenance, indent=2) + '\n')
    cc, cxx = shutil.which('gcc'), shutil.which('g++')
    if not cc or not cxx:
        raise RuntimeError('gcc and g++ are required')
    common = ['-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
              '-Wno-unused-but-set-variable', '-Wno-sign-compare']
    subprocess.run([cc, '-std=gnu11', *common, '-c', str(output / 'r52_reference.c'),
                    '-o', str(output / 'r52_reference.o')], check=True, timeout=60)
    binary = output / 'terra_r52_reference_test.exe'
    subprocess.run([cxx, '-std=gnu++17', *common, '-I' + str(driver), '-I' + str(output),
                    str(root / 'tests/terra_r52_reference_test.cpp'),
                    str(output / 'r52_reference.o'), '-o', str(binary)], check=True, timeout=60)
    subprocess.run([str(binary)], check=True, timeout=10)


if __name__ == '__main__':
    main()

# end of run_r52_reference_tests.py
