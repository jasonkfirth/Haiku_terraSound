/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_sound_reference_matrix.md

    Purpose:

        Provide a compact evidence ledger for the Terra audio driver.

    Responsibilities:

        * identify hardware facts and source authorities
        * record the values that the Haiku implementation must preserve
        * distinguish exact R52 behavior from intentional Haiku policy
        * retain the target safety boundaries

    This file intentionally does NOT contain:

        * the detailed equivalence argument
        * a target test transcript
        * installation authorization
*/

# Terra Sound Reference Matrix

## Purpose

This matrix is the evidence ledger for the Asus C202S / Terra sound driver.
Every risky driver action should point back to one of these rows before it is
attempted on Haiku.

## Source priority

1. Exact ChromiumOS R52 kernel revision
   `72862e82e8292ef7a71217fa974779a1289d1391`.
2. Exact Terra R52 board overlay revision
   `fa240298fbf4b26fbd2824ac1254188b704f56d6`.
3. Exact R52 coreboot and depthcharge revisions recorded in
   `third_party/linux_audio/README.md`.
4. Haiku read-only probes and photographed KDL evidence from this C202S.
5. Later Linux sources for fixes and structural comparison only.
6. BSD sources for ownership and safety structure only, never for Terra
   constants, topology, or codec register values.
7. Windows packages as static metadata only.

Windows packages are not source authority. INF files, hardware IDs, service
names, and firmware names can be useful hints, but proprietary binaries are not
ported and are not executed on the Haiku target.

The pinned Linux trees and file hashes are recorded in
`docs/linux_haiku_equivalence_audit.md`. The adjacent BSD comparison is recorded
in `docs/bsd_haiku_equivalence_audit.md`. The Linux audit is the authority when
this short matrix and an older experiment note disagree.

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
| LPE DDR/firmware memory | `0x20000000`, length `0x00200000` | Verified Haiku ACPI owner snapshot on Terra |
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
| Front-end format | stereo `S16_LE` | R52 `sst-mfld-platform-pcm.c` |
| Front-end rate | `48000` Hz | R52 `cht_aif1_startup()` |
| Haiku period | 240 frames, 960 bytes | Intentional 5 ms Haiku geometry |
| Linux period constraint | no exact R52 240-frame constraint | R52 machine driver compared with later kernel tip |
| Ring | four periods, 3,840 bytes in one 4,096-byte area | Haiku multi_audio adaptation |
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
| IRQ policy | install handler masked; unmask only after START publishes running state | R52 interrupt flow plus Haiku race prevention |
| Resource ownership | IRAM, DRAM, SHIM, mailbox, and DDR mappings belong to the lifetime of the `808622A8` attachment | Linux `sst_acpi.c` maps all five once during probe |
| LPE memory resource | ACPI memory resource index `0` | Linux `byt_rvp_res_info.acpi_lpe_res_index` |
| Firmware memory resource | ACPI memory resource index `2` | Linux `byt_rvp_res_info.acpi_ddr_index` |
| SST IPC interrupt | ACPI IRQ resource index `5` | Linux `byt_rvp_res_info.acpi_ipc_irq_index` |
| Timestamp stride | 76 packed bytes | ChromeOS `struct snd_sst_tstamp` |
| Diagnostic linux-load policy | reuse the ACPI owner's stable mappings and preserve exact Linux word-copy semantics | R52 `sst_acpi.c`, R52 `sst_loader.c`, and the `2026-07-26` mapping regression |
| Firmware source ownership | copy the complete request into one locked kernel allocation before parsing; keep it alive through the synchronous load | Linux `request_firmware()` plus `ctx->fw_in_mem`, and successful Terra `2026-05-18-linux-word-count-1` |
| Post-boot operations | header-only once firmware is running | Avoid re-entering firmware parser/copy path for SSP diagnostics |

## RT5650 internal-speaker requirements

| Area | Required value or behavior | Evidence |
| --- | --- | --- |
| Reset | register `0x00 = 0` and 20 ms bounded settle | R52 Linux and depthcharge |
| Private patch | `3d=3600`, `1c=fd20`, `20=611f`, `21=4040`, `23=0004` | R52 Linux and depthcharge |
| Public patch | `ASRC4=0120`, `f6=0100` | R52 Linux codec probe |
| Preserved probe state | do not force `PWR_ANLG1=0002`, `IL_CMD3=6728`, or private `3a=0000` | Pinned R52 probe plus R81 live values `e8da`, `6724`, and `0002` |
| PLL | 19.2 MHz MCLK to 24.576 MHz, controls `0f03` and `3000` | R52 machine driver and `rl6231` calculation |
| AIF1 | mask `8133`, value `8123` | R52 set_fmt plus 24-bit backend hw_params |
| TDM | mask `8ff0`, value `85a0` | R52 four-slot, 24-bit RT5650 calculation |
| ASRC source | `ASRC2=1111` | R52 machine initialization |
| Speaker route | active-low UCM masks `4040`, `4040`, `0002`, `0002`, `2001`, `c0c0` | Terra R52 `HiFi.conf` and codec controls |
| R52 class-D protection | private `1c=fd20`, `A0=a0a8`, `A1=0059`; detector clock `GEN3=0200` only while active | Pinned R52 probe and speaker event |
| Other class-D controls | retain `SPK_FUNC_LIM=3333`, over-current `8c=0007`, output mode `8d=0000`, PV/gain `92=0000` | R52 does not write them; R81 live read-only snapshot |
| Power | focused I2S1, stereo DAC, mixer, volume, PLL, and class-D bits only | R52 DAPM graph |
| Bias and depop | OFF to STANDBY to PREPARE, `0x1140`, 40 ms depop settle, then PREPARE settle | R52 codec bias callback and ASoC DAPM sequencing |
| Shutdown | mute, class-D off, playback power off, PLL off, RCCLK, bias off | R52 DAPM and bias sequence |
| I2C ownership | acquire bus, execute one transfer, release bus | Haiku I2C device interface and in-tree I2C drivers |
| Codec programmer | kernel playback lifecycle only; userland register helper excluded from production | serialized R52 codec/DAPM ownership |
| SST driver instance | one device-manager module at `/dev/audio/hmulti/terra_sound/0`; no duplicate legacy binary | Linux has one card-private SST context and one serialized IPC owner |
| MCLK ownership | coreboot leaves 19.2 MHz platform clock zero on | exact Terra/Strago coreboot |
| External speaker control | no amplifier GPIO; `SATA_GP0` is already high and SSP2 pads are native | exact Terra/Strago coreboot GPIO and ACPI tables |
| Codec-local self-test | 800 Hz one-shot, DAC R2 to mono-left DAC2 to SPK MIXL; diagnostic-only because the R82 live pass caused one post-test jack-mode recovery and no acoustic output | Linux RT5650 haptic fields, R52 route, R82 model and live tests |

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
| `safe-load` | `safe-copy`, DCCM physical DDR base, DSP start, and firmware init IPC wait |
| `buffer-exchange` | START succeeded and busy interrupt unmasked after state publication |
| any raw map, selected-block, reset-only, copy-only, or post-boot write request | rejected before reset or MMIO; these are historical diagnostic paths, not production operations |
| `force-stop` | DROP completes before codec power-down; allocation retained for restart |
| `speaker-self-test` | do not repeat in routine testing; R82 restored all listed registers but provoked one codec recovery and produced no 800 Hz acoustic trace |
| automatic codec reset recovery | a jack-mode mismatch alone is insufficient; require independent I2S1, PLL1, and digital-power reset defaults (R84 local candidate) |
| user-buffer copy | validate the complete user-side address range before Haiku's fault-handling copy, including nested multi_audio pointers (R84 local candidate) |
| failed self-test restoration | retain both errors, attempt full power-down including diagnostic DAC2/filter resources, invalidate initialized state (R84 local candidate) |
| final close | DROP, FREE, route off, SSP off, IDLE, codec power-down |
| any target playback | every gate in `linux_haiku_equivalence_audit.md` passes offline |

The [2026-09-04 source review](driver_source_review_20260904.md) documents these
R84 changes and their offline tests. They are not a new live success claim.
The lockup-investigation gate precedes deployment or playback.

/* end of terra_sound_reference_matrix.md */
