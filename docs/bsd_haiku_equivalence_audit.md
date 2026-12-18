/*
    Project: Haiku Terra Sound
    --------------------------

    File: bsd_haiku_equivalence_audit.md

    Purpose:

        Record the source-backed comparison between current BSD audio
        implementations and the Haiku Terra driver.

    Responsibilities:

        * pin every BSD source revision used by the audit
        * distinguish executable drivers from imported or disabled code
        * identify transferable firmware, IPC, interrupt, and lifetime rules
        * reject constants and sequences for different SST and codec generations

    This file intentionally does NOT contain:

        * a substitute for the ChromiumOS R52 Terra reference
        * permission to install or test a driver on the Chromebook
        * a claim that an adjacent BSD driver supports Terra
*/

# BSD to Haiku Audio Equivalence Audit

## Result

No audited BSD source contains an executable end-to-end driver for Terra's
`808622A8` SST engine, `fw_sst_22a8.bin` firmware, `10EC5650` codec, SSP2
link, and RT5650 speaker path.

The Linux and ChromiumOS R52 sources remain the only machine-level authority.
The BSD sources are useful for ownership and safety comparisons, but they do
not provide a missing RT5650 register value or speaker amplifier sequence.

No Chromebook install, reboot, firmware load, or playback operation was
performed during this audit.

## Pinned sources

The source trees were read at the following revisions on 2026-08-01:

| Source | Revision | Role in this audit |
| --- | --- | --- |
| [FreeBSD `freebsd-src`](https://github.com/freebsd/freebsd-src/tree/16e47f317c4ce2be5fed530bf8a9af9f9bf55364) | `16e47f317c4ce2be5fed530bf8a9af9f9bf55364` | Official sound, ACPI, and x86 driver tree |
| [OpenBSD `src`](https://github.com/openbsd/src/tree/59ec3ab4d1073801b895d621a20779dfa11c8980) | `59ec3ab4d1073801b895d621a20779dfa11c8980` | Official audio and i915 LPE integration tree |
| [NetBSD `src`](https://github.com/NetBSD/src/tree/01bb5fdac48f5ae014ae903602be631c468c5141) | `01bb5fdac48f5ae014ae903602be631c468c5141` | Official audio, device-tree, and i915 integration tree |
| [DragonFlyBSD](https://github.com/DragonFlyBSD/DragonFlyBSD/tree/d8b4bdf9c364dc527c894fc1fa613c4d7e38d969) | `d8b4bdf9c364dc527c894fc1fa613c4d7e38d969` | Official sound, i915, and Chromebook HDA tree |
| [FreeBSD `acpi_intel_sst` out-of-tree driver](https://github.com/spagu/acpi_intel_sst/tree/76ecb26cd3d7f6e1880309cbeb12edd7b970be4f) | `76ecb26cd3d7f6e1880309cbeb12edd7b970be4f` | Adjacent Haswell/Broadwell catpt implementation |

The official trees were searched by path and content for `808622A8`,
`10EC5650`, `fw_sst_22a8`, `rt5650`, `intel_sst`, `acpi_intel_sst`, and
`catpt`. Candidate sound, codec, ACPI, x86, i915 LPE, and Chromebook paths
were then inspected directly. Device-tree descriptions and imported Linux
files were not counted as native executable drivers.

## Platform match matrix

| Requirement | FreeBSD | OpenBSD | NetBSD | DragonFly | Out-of-tree FreeBSD SST |
| --- | --- | --- | --- | --- | --- |
| `808622A8` SST driver | absent | absent | absent | absent | no, uses `INT3438` / PCI `8086:9cb6` |
| `fw_sst_22a8.bin` loader | absent | absent | absent | absent | explicitly incompatible; uses `IntcSST2.bin` |
| `10EC5650` / RT5650 codec driver | absent | absent | no native driver | absent | no, uses RT286 / ALC3263 |
| Terra SSP2, DSP_B, four 24-bit slots | absent | absent | absent | absent | no, uses SSP0, I2S, stereo 16-bit defaults |
| Terra RT5650 speaker route | absent | absent | absent | absent | no, uses RT286 HDA-style verbs and Dell GPIO6 |
| Native PCM implementation for this path | absent | absent | absent | absent | FreeBSD `sound(4)`, but for a different SST generation |

## Official BSD tree findings

### FreeBSD

The current official FreeBSD sound, ACPI, and x86 driver paths contain no
Terra SST or RT5650 implementation. RT5640, RT5645, and RT5650 names found in
the tree are imported device-tree binding documents, not FreeBSD codec or
machine drivers. The generic `sys/dev/sound/fdt/audio_soc.c` layer does not
add the missing codec, firmware, or machine-specific implementation.

The separate `acpi_intel_sst` repository is not present in the official
FreeBSD tree at the pinned revision. It must be evaluated as an adjacent
out-of-tree driver, not as proof of official FreeBSD Terra support.

### OpenBSD

OpenBSD carries an imported i915 file named `intel_lpe_audio.c`. Its own
documentation states that this is an HDMI or DisplayPort DMA interface and is
unrelated to the SST audio engine. The OpenBSD implementation returns stubs or
`ENOSYS`, keeps the operative bridge code under `notyet`, and reports no LPE
device from its detection function.

It therefore supplies neither the analog SST transport nor the RT5650 codec
path needed by Terra.

### NetBSD

NetBSD contains an RT5650 device-tree node for the Mediatek MT8173 Elm ARM
Chromebook. That is hardware description imported with the Linux device-tree
sources. No matching native RT5650 codec driver is present.

NetBSD also compiles a native `intel_lpe_audio.c` wrapper for i915. Every
operation in that wrapper is a no-op. The complete imported bridge exists in
the distribution tree, but the build selects the stub instead.

### DragonFlyBSD

DragonFly contains the same i915 HDMI LPE bridge source, but its implementation
is disabled with `#if 0`; initialization returns `ENODEV`. It is not an SST
analog-audio driver.

DragonFly also has an Acer C720 Realtek HDA patch with Chromebook-specific
private coefficients, jack setup, and class-D controls. This is useful evidence
that Chromebook internal speakers often need a board-specific private patch.
It is not register-compatible with Terra. It uses HDA coefficient access on an
ALC codec, while Terra uses the RT5650 I2C register map. None of its numeric
values may be copied into `TerraRt5650Codec.cpp`.

## Out-of-tree FreeBSD SST comparison

The `spagu/acpi_intel_sst` driver targets Haswell and Broadwell-U systems such
as the Dell XPS 13 9343. Its documented path is:

```text
PCI 8086:9cb6 or ACPI INT3438
    -> catpt IPC and IntcSST2.bin
    -> SSP0, I2S, 48 kHz stereo
    -> RT286 / ALC3263 at I2C address 0x1c
```

Terra's path is materially different:

```text
ACPI 808622A8
    -> Atom SST IPC and fw_sst_22a8.bin
    -> SSP2, DSP_B, inverted BCLK, four 24-bit slots
    -> RT5650 at I2C address 0x1a
```

The FreeBSD driver's README marks `fw_sst_22a8.bin` as incompatible. Its SHIM
layout, reset bits, mailbox format, stream allocation protocol, SSP port, codec
verbs, and speaker GPIO are consequently not Terra reference values.

### Safety patterns confirmed

The adjacent driver independently confirms several rules already implemented
in the Haiku driver:

- Initialize IPC state before installing a shared interrupt handler.
- Serialize the complete send, wait, and completion cycle with one command
  owner.
- Keep the command-owner lock separate from short interrupt-shared state.
- Bound every DSP reset, boot, IPC, DMA-stop, and SSP-stop wait.
- Keep firmware, IPC, SSP, DMA, PCM, codec, and jack responsibilities separate.
- Keep firmware backing storage valid across any operation that may reload it.
- Mask or remove interrupts before destroying the state and mappings used by
  the handler.

The Haiku driver already follows these rules through its lifetime ACPI owner
mappings, SST operation semaphore, short playback spinlock, masked handler
installation, bounded polling, and teardown ordering.

### FreeBSD details that must not be copied

The source audit also found safety weaknesses in the adjacent implementation:

- Firmware target validation uses `ram_offset + size > limit`. Both values are
  32-bit, so malformed input can wrap before the comparison.
- Module and block cursor checks also use addition before comparison in several
  places.
- A one-to-three-byte firmware tail is packed into a final 32-bit write, but
  the destination check covers the payload size rather than the rounded MMIO
  access. A block ending at the RAM limit can therefore write past it.
- Firmware block offsets are not required to be 32-bit aligned before
  `bus_write_4()`.
- An invalid FW_READY mailbox pointer is replaced with DRAM base instead of
  failing the boot.
- FW_READY mailbox offsets and sizes are not validated as complete ranges.
  Later IPC code uses fixed 1 KiB request and 256-byte reply limits without
  enforcing the sizes advertised by firmware.
- The generic SSP configuration routes I2S, left-justified, and DSP_A requests
  through the same I2S register setup. DSP_B is not implemented.

These observations do not establish a problem on the driver's tested
Broadwell machine with its expected firmware. They do mean the code should not
be used as a safety authority for malformed input or as a source of Terra
constants.

## Haiku comparison

| Area | BSD lesson | Current Haiku state | Audit decision |
| --- | --- | --- | --- |
| Firmware parsing | Validate before MMIO | Exact image size and signature, subtractive extent checks, bounded module and block plan | equivalent or stricter |
| Firmware MMIO | Use 32-bit stores | Only the complete `size / 4` dwords are written; no padded partial write is issued | stricter and Linux-equivalent |
| Destination extents | Reject out-of-range blocks | Subtractive `size > limit - offset` checks and stable owner mapping sizes | stricter |
| IPC ownership | One transaction owner | SST operation semaphore covers the full synchronous transaction | equivalent |
| Interrupt state | Initialize first, mask during transitions | Handler installed while busy is masked; START publishes state before unmask | stricter for first-period race |
| Interrupt lifetime | Tear down before backing state | Busy masked, handler removed, then pointers and semaphore cleared | equivalent |
| Reply mailbox | Read before acknowledge | Payload length and fixed Terra receive offset validated before mailbox access | equivalent and platform-specific |
| SSP | Configure while stopped | Fixed R52 SSP2 command and slot map, not generic guessed register values | correct Terra authority |
| Codec and speaker | Board private setup matters | Exact R52 RT5650 patch, Terra UCM route, and measured register snapshots | correct Terra authority |
| PCM exchange | Separately owned ring state | One locked kernel area, fixed geometry, period semaphore, bounded stop | same safety shape |

## Actionable outcome

No Haiku source change is justified by the BSD comparison.

The audit closes two possible wrong turns:

1. Do not replace the R52 Atom SST path with FreeBSD catpt constants or
   `IntcSST2.bin` handling.
2. Do not borrow DragonFly Acer C720 class-D coefficient values for the RT5650.

The unresolved internal-speaker silence remains below the already verified
SST transport and must continue to be compared against the exact Terra Linux
codec, UCM, board wiring, and physical amplifier behavior. The BSD sources do
not move that boundary.

/* end of bsd_haiku_equivalence_audit.md */
