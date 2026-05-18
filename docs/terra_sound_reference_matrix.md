# Terra Sound Reference Matrix

## Purpose

This matrix is the evidence ledger for the Asus C202S / Terra sound driver.
Every risky driver action should point back to one of these rows before it is
attempted on Haiku.

## Source priority

1. ChromeOS 3.18 Linux kernel sources for Terra-era behavior.
2. Current Linux sources for fixes and clearer structure.
3. ChromeOS depthcharge sources for minimal early-boot codec setup hints.
4. Haiku read-only probes from the C202S target.
5. Windows driver packages as static metadata only.

Windows packages are not source authority. INF files, hardware IDs, service
names, and firmware names can be useful hints, but proprietary binaries are not
ported and are not executed on the Haiku target.

Primary upstream source URLs:

- ChromeOS 3.18 machine driver:
  `https://chromium.googlesource.com/chromiumos/third_party/kernel/+/chromeos-3.18/sound/soc/intel/boards/cht_bsw_rt5645.c`
- ChromeOS depthcharge codec setup hints:
  `https://chromium.googlesource.com/chromiumos/platform/depthcharge/+/master/src/drivers/sound/rt5645.c`
- Local current Linux references:
  `third_party/linux_audio/current/`
- Local ChromeOS 3.18 references:
  `third_party/linux_audio/chromeos-3.18/`

## Confirmed hardware identity

| Area | Value | Evidence |
| --- | --- | --- |
| Machine | Asus C202S / Terra Chromebook | User hardware and ACPI board notes |
| LPE ACPI HID | `808622A8` | Haiku ACPI probe, `docs/audio_probe_notes.md` |
| Codec ACPI HID | `10EC5650` | Haiku ACPI probe, `docs/audio_probe_notes.md` |
| Codec I2C bus | `/dev/bus/i2c/1/bus_raw` | `docs/rt5650_i2c_confirmation.md` |
| Codec I2C address | `0x1a` | `docs/rt5650_i2c_confirmation.md` |
| Codec ID | vendor `0x10ec`, device `0x6419` | `docs/rt5650_i2c_confirmation.md` |
| LPE MMIO | `0x91000000`, length `0x00200000` | Haiku ACPI resource probe |
| LPE DDR/IMR | `0x20000000`, length `0x00200000` | Haiku ACPI resource probe |
| LPE IRQs | `24` through `29` | Haiku ACPI resource probe |

## Linux and ChromeOS behavior to preserve

| Area | Required value | Primary source |
| --- | --- | --- |
| ALSA card | `chtrt5650` | ChromeOS `cht_bsw_rt5645.c` |
| Codec DAI | `rt5645-aif1` | ChromeOS `cht_bsw_rt5645.c` |
| CPU DAI | `ssp2-port` | ChromeOS `cht_bsw_rt5645.c` |
| Firmware | `intel/fw_sst_22a8.bin` | Linux SST ACPI match |
| Backend rate | `48000` Hz | ChromeOS `cht_bsw_rt5645.c` |
| Backend channels | stereo | ChromeOS `cht_bsw_rt5645.c` |
| Backend format | `S24_LE` | ChromeOS `cht_bsw_rt5645.c` |
| SSP slots | 4 slots, 24 bits | ChromeOS `cht_bsw_rt5645.c` |
| SSP format | DSP_B, inverted bit clock, normal frame clock | ChromeOS `cht_bsw_rt5645.c` |

## SST firmware loader facts

| Area | Required behavior | Evidence |
| --- | --- | --- |
| Firmware signature | `$SST` | Haiku parser and Linux SST headers |
| Firmware size | `701694` bytes total | Haiku parser |
| Module count | `1` | Haiku parser |
| Copy method | explicit 32-bit stores, `size / 4` words | Linux `memcpy32_toio()` calls `__iowrite32_copy(..., count / 4)` |
| Mandatory precondition | SHIM reset before IRAM/DRAM/DDR writes | Haiku target experiments |
| DCCM DDR base | physical DDR resource, `0x20000000` | Haiku ACPI plus Linux `ctx->ddr_base` |
| Init IPC | firmware raises large message ID `0x01` | Haiku target IPC capture |
| Receive mailbox | mailbox base + `0x400` | Linux mailbox layout and Haiku correction |
| IRQ policy | keep busy interrupt masked until real IRQ handler exists | Haiku stability requirement |
| Resource ownership | LPE firmware mappings belong under `808622A8` attachment | Linux `sst_acpi.c` maps resources from the LPE ACPI device |
| Diagnostic linux-load policy | preserve Linux firmware semantics, not raw persistent mapping | `2026-05-18-linux-word-count-1` after persistent mapping and padded-tail panics |
| Firmware ownership | cache firmware in kernel context before loading | Linux `request_firmware()` plus `ctx->fw_in_mem` |
| Post-boot operations | header-only once firmware is running | Avoid re-entering firmware parser/copy path for SSP diagnostics |

## RT5650 evidence to gather next

| Area | Status | Next safe evidence step |
| --- | --- | --- |
| Public register state | Partially captured by setup helper | Run `terra_i2c_codec_probe /dev/bus/i2c/1/bus_raw --public-dump` |
| Private registers | Not captured safely yet | Add a separate codec-only private-register probe |
| PLL/MCLK route | Survives but no audible tone yet | Compare public dump before and after setup |
| RC clock route | Unsafe | Keep behind `--unsafe-allow-rcclk` |
| Headphone route | Public mixer route not enough yet | Compare Linux/depthcharge private writes before retry |

## Windows reference notes

CoolStar publishes a `csaudiosstcatpt` installer tree with INF and driver
artifacts. The observed INF is for `ACPI\INT3438`, service
`CsAudioSSTCatPt`, firmware `IntcSST2.bin`, and WDM speaker/microphone
interfaces. That is related Chromebook SST audio evidence, but it is not a
confirmed match for Terra's `808622A8` path.

Use Windows packages only to answer:

- which ACPI IDs are claimed
- which firmware filenames are used
- which codec/topology names appear
- whether metadata agrees with Linux/ChromeOS evidence

Do not port code from Windows binaries.

## Safety gates

| Driver operation | Required prerequisite |
| --- | --- |
| `validate-firmware` | none, no hardware writes |
| `reset-only` | explicit user request |
| `map-only-*` | reset in the same request |
| `copy-*` | reset in the same request |
| `safe-image` | reset and known-safe block copies in the same request |
| `safe-image-through N` | diagnostic safe-image copy through block `N` |
| `boot-firmware` | reset plus full firmware copy |
| `linux-copy` | reset in same request, firmware-table order, 32-bit MMIO copy, full payloads |
| `linux-load` | `linux-copy`, DCCM physical DDR base, DSP start, firmware init IPC wait |
| `ssp-only` | firmware already running and init IPC already acknowledged |
| `configure-ssp` | firmware boot and init IPC acknowledgement |
| `route-playback` | SSP configured |
| `alloc-stream` | route selected |
| `start-stream` | stream allocated |

/* end of terra_sound_reference_matrix.md */
