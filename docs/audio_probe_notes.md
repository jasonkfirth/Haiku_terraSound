# Terra Audio Probe Notes

## Scope

This tree is solely for sound bring-up on the Asus C202S/Terra Chromebook.
Non-audio driver work was intentionally removed from this repository.

## Confirmed On The Haiku Target

The machine at `192.168.250.3` answered telnet and FTP.

After one later reboot the machine was alive locally but did not immediately
return on the network because Wi-Fi had forgotten the saved access point
password. That matters for bring-up interpretation: a missing telnet/FTP
session is not by itself proof of an audio-driver hard lock. Treat network
loss and kernel lock as separate failure classes unless the local console also
stops responding.

`listdev` reports the audio PCI function as:

```text
device Multimedia controller (Audio device) [4|3|0]
  vendor 8086: Intel Corporation
  device 2284: Atom/Celeron/Pentium Processor x5-E8000/J3xxx/N3xxx Series High Definition Audio Controller
```

The full platform is Braswell or Cherry Trail class:

```text
8086:2280 SoC Transaction Register
8086:22b1 Integrated Graphics Controller
8086:2284 High Definition Audio Controller
8086:229c PCU
```

Haiku version on the target:

```text
Haiku haiku64-fbc R1~beta5+development hrev59642 Apr 22 2026 x86_64
```

Published audio device directory:

```text
/dev/audio/hmulti
```

Installed stock Haiku audio driver path:

```text
/boot/system/add-ons/kernel/drivers/bin/hda
/boot/system/add-ons/kernel/drivers/dev/audio/hmulti/hda
```

The first syslog probe did not return matching lines for:

```text
audio sound hda i2s sst sof codec realtek rt56 alc cras 2284
```

After rebooting and probing again, syslog showed that Haiku's stock HDA driver
does bind the PCI function:

```text
PCI: bus 0, device 27, function 0: vendor 8086, device 2284
HDA: Detected controller @ PCI:0:27:0, IRQ:16, type 8086/2284 (8086/7270)
hda: HDA v1.0, O:4/I:4/B:0, #SDO:1, 64bit:yes
```

That path exposes HDMI-style digital pin widgets, then fails to create an
active audio codec:

```text
hda_audio_group_get_widgets failed for playback stream
hda_audio_group_get_widgets failed for record stream
hda: no active codec
```

This means the stock HDA path is useful evidence, but it is not the internal
speaker/headset solution.

## Confirmed ACPI Codec Visibility

Haiku's ACPI namespace contains the Realtek codec:

```text
I2C5     DEVICE (808622C1)
    RTEK     DEVICE (10EC5650)
        _HID     STRING
        _CID     PACKAGE
        _DDN     STRING
        _UID     INTEGER
        _CRS     METHOD
        _STA     METHOD
```

It also contains the Intel low-power audio engine:

```text
LPEA     DEVICE (808622A8)
    _HID     STRING
    _CID     STRING
    _UID     INTEGER
    _DDN     STRING
    _PR0     PACKAGE
    _CRS     METHOD
    _STA     METHOD
    PLPE     POWER
```

The native Haiku ACPI-call probe confirmed both nodes are present and enabled:

```text
\_SB.PCI0.I2C5.RTEK._STA: integer 0x0000000f
\_SB_.PCI0.I2C5.RTEK._STA: integer 0x0000000f
\_SB.PCI0.LPEA._STA: integer 0x0000000f
\_SB_.PCI0.LPEA._STA: integer 0x0000000f
```

The important conclusion is now firm: Terra exposes `10EC5650` on `I2C5` and
`808622A8` as the LPE audio engine. This matches the Linux/ChromeOS
`cht-bsw-rt5645` plus RT5650 path.

## Current Linux And ChromeOS Lead

The board lead is:

```text
GOOGLE-Terra-1.0
```

The likely ALSA card name is:

```text
chtrt5650
```

The relevant Linux machine driver is:

```text
sound/soc/intel/boards/cht_bsw_rt5645.c
```

Despite the filename, that driver supports both RT5645 and RT5650 codec
variants. The ChromeOS 3.18 source maps ACPI HID `10EC5650` to codec type
RT5650 and card name `chtrt5650`.

## What The Linux Driver Teaches Us

The driver is not only a PCI HDA driver. It is an ALSA SoC machine driver for
Cherry Trail and Braswell boards. It ties together:

- the Intel low-power audio controller path
- the RT5645/RT5650 I2C codec
- the SSP2 audio link
- board-specific DAPM routes for speakers, headset, internal microphone, and
  digital microphones
- jack detection through the Realtek codec driver

Important behavior to preserve when porting:

- Backend audio is fixed up to 48 kHz, stereo, 24-bit samples.
- The codec DAI is `rt5645-aif1`.
- The RT5650 route uses the `chtrt5650` card name.
- Headset jack reporting includes headphone, microphone, and button bits on
  RT5650.
- The board routing matters as much as the controller registers.

## Local Reference Sources

The audio-only upstream references are stored under:

```text
third_party/linux_audio/current/
third_party/linux_audio/chromeos-3.18/
```

The most useful files are:

```text
third_party/linux_audio/current/sound/soc/intel/boards/cht_bsw_rt5645.c
third_party/linux_audio/current/sound/soc/codecs/rt5645.c
third_party/linux_audio/current/sound/soc/codecs/rt5645.h
third_party/linux_audio/chromeos-3.18/sound/soc/intel/boards/cht_bsw_rt5645.c
```

Useful local Haiku probe files:

```text
tools/haiku/terra_acpi_probe.cpp
scripts/run_haiku_acpi_probe.ps1
haiku_overlay/src/add-ons/kernel/drivers/audio/terra_sound_probe/TerraSoundProbe.cpp
```

## Haiku Consequence

Haiku's existing HDA driver may attach to `8086:2284` because the PCI class is
multimedia/audio. That would mostly help identify whether any HDA-like HDMI or
controller path exists.

The internal speakers and headset are probably a separate Intel SST/I2S plus
RT5650 codec path. A useful Haiku driver should therefore start with a probe
stage that reports:

- PCI function `8086:2284`
- ACPI device IDs, especially `10EC5650`
- I2C controller and codec address
- whether Haiku exposes enough ACPI resources for the codec
- whether the existing Haiku HDA driver binds
- what device nodes appear under `/dev/audio`

## Confirmed LPE Resource Visibility

The corrected ACPI resource probe now confirms that `\_SB.PCI0.LPEA` is
present, enabled, and describes the expected Cherry Trail/Braswell low-power
audio resources:

```text
_STA: 0x0000000f
LPE MMIO: 0x91000000 length 0x00200000
secondary MMIO: 0x9131e000 length 0x00001000
LPE DDR/IMR resource: 0x20000000 length 0x00200000
IRQs: 24, 25, 26, 27, 28, 29
```

The installed `terra_sound` diagnostic driver can map the functional LPE
sub-blocks through the first MMIO resource. After the latest reboot the SHIM,
SSP2, and mailbox windows were readable instead of returning all `ffffffff`:

```text
lpe_shim_snapshot: 01e40001 00007900 00000000 ...
lpe_ssp2_snapshot: 00000000 43000000 0000f004 00000000 3e5caffe ...
lpe_mbox_snapshot: 20000000 00200000 ...
```

That result moves the bring-up from discovery into transport work. The next
major dependency is the Intel Atom SST firmware path used by Linux for this
machine class:

```text
intel/fw_sst_22a8.bin
```

The Linux ACPI match table selects that firmware for Cherry Trail machines
using the `cht-bsw-rt5645` driver, including the RT5645/RT5650 codec family.

The firmware has been staged locally from the upstream `linux-firmware`
repository:

```text
third_party/linux_firmware/intel/fw_sst_22a8.bin
```

A read-only parse of the image matches Linux's Atom SST loader expectations:

```text
signature: $SST
file_size: 701662
actual_size: 701694
modules: 1
file_format: 256
module 0 signature=$SST size=701642 blocks=19 type=65535 entry=0x00000000
```

The module contains:

```text
CUSTOM_INFO: 1384 bytes
DDR:         103794 bytes at 0x00001000
DDR:         361280 bytes at 0x0001a580
IRAM:        several small setup blocks and one 74348-byte block
DRAM:        28944 bytes at 0x00000010
DRAM:        130528 bytes at 0x00007120
DDR:         256 bytes at 0x00080000
```

The exact block table can be reproduced with:

```text
tools/haiku/terra_sst_firmware_probe.cpp
```

## Firmware Copy Bring-up Status

The first two write-capable firmware-copy attempts both hard locked the target.
These were explicit helper-triggered writes, not ordinary diagnostic reads.

The full copy attempt locked before returning from:

```text
/boot/home/terra_sst_firmware_copy
```

The selective IRAM-only attempt also locked:

```text
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  iram
```

This tells us the failure is not just the DDR/IMR resource at `0x20000000`.
The next test must target a single firmware block, starting with IRAM block 3:

```text
block 3: type=IRAM size=352 ram_offset=0x00000000
host address: 0x910c0000
```

If a one-block IRAM copy still locks, the working assumption should become:
the LPE firmware RAM windows are not safely writable until the SHIM reset/start
sequence or an additional clock/power gate has been applied.

The one-block test was performed and also hard locked:

```text
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  iram \
  3
```

That narrows the immediate fault to the first write into LPE IRAM at host
address `0x910c0000`. The next bring-up step should stop slicing firmware and
instead reproduce Linux's SHIM reset-before-copy sequence as an explicit,
separate experiment.

The next planned helper mode is:

```text
reset+iram 3
```

That means:

```text
1. Map SHIM only.
2. Apply Linux's reset-before-copy CSR sequence.
3. Copy only firmware block 3 to IRAM offset 0.
4. Report SHIM CSR before/asserted/released if the machine survives.
```

The `reset+iram 3` experiment survived and copied block 3:

```text
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80000001
firmware_copy_selected_block: 3
firmware_copy_last_block: module=0 block=3 type=1 offset=0x00000000 size=352
shim_reset_status: 0x00000000
shim_reset_csr: before=0x0000790001e40001 asserted=0x0000790001e40007 released=0x0000790001e40006
firmware_copy_totals: iram=352 dram=0 ddr=0
firmware_copy_extents: iram_end=0x00000160 dram_end=0x00000000 ddr_end=0x00000000
```

Conclusion:

```text
IRAM writes lock before SHIM reset.
IRAM writes can succeed after SHIM reset.
```

The next safe escalation is `reset+iram` without a selected block, which copies
all IRAM firmware blocks but still avoids DRAM, DDR, and DSP start.

The `reset+iram` escalation succeeded after correcting the diagnostic counters:

```text
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80000001
firmware_copy_last_block: module=0 block=15 type=1 offset=0x000006a0 size=74348
shim_reset_csr: before=0x0000790001e40001 asserted=0x0000790001e40007 released=0x0000790001e40006
firmware_copy_totals: iram=75152 dram=0 ddr=0
firmware_copy_extents: iram_end=0x0001290c dram_end=0x00000000 ddr_end=0x00000000
```

This confirms that all IRAM firmware writes are safe after SHIM reset. The next
memory class to test is DRAM.

The `reset+dram` test also succeeded:

```text
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80000002
firmware_copy_last_block: module=0 block=17 type=2 offset=0x00007120 size=130528
shim_reset_csr: before=0x0000790001e40006 asserted=0x0000790001e40007 released=0x0000790001e40006
firmware_copy_totals: iram=0 dram=159472 ddr=0
firmware_copy_extents: iram_end=0x00000000 dram_end=0x00026f00 ddr_end=0x00000000
```

This confirms that both LPE firmware RAM windows, IRAM and DRAM, are writable
after SHIM reset. DDR remains the final memory-copy class to verify.

The `reset+ddr` test succeeded as well:

```text
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80000004
firmware_copy_last_block: module=0 block=18 type=5 offset=0x00080000 size=256
shim_reset_csr: before=0x0000790001e40006 asserted=0x0000790001e40007 released=0x0000790001e40006
firmware_copy_totals: iram=0 dram=0 ddr=465330
firmware_copy_extents: iram_end=0x00000000 dram_end=0x00000000 ddr_end=0x00080100
```

All firmware memory classes are now proven writable after SHIM reset. The next
copy test is `reset+all`, which reproduces the full Linux-style copy order
while still avoiding DSP start.

The full `reset+all` copy succeeded:

```text
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80000007
firmware_copy_last_block: module=0 block=18 type=5 offset=0x00080000 size=256
shim_reset_csr: before=0x0000790001e40006 asserted=0x0000790001e40007 released=0x0000790001e40006
firmware_copy_totals: iram=75152 dram=159472 ddr=465330
firmware_copy_extents: iram_end=0x0001290c dram_end=0x00026f00 ddr_end=0x00080100
```

The firmware copy loader is therefore viable. The next high-risk operation is
DSP start/release from stall, followed by mailbox IPC observation.

The next planned experiment is:

```text
reset+all+start
```

This adds Linux's post-download DCCM writes before releasing the DSP:

```text
DRAM + 0x0 = 0xc0000000
DRAM + 0x4 = 0x00000001
```

The driver then applies the SHIM start sequence and records CSR plus IPC
register snapshots if the machine survives.

The first `reset+all+start` test survived:

```text
firmware_copy_status: 0x00000000
firmware_copy_flags: 0xc0000007
dccm_config: ddr_base=0xc0000000 feature=0x00000001
shim_start_status: 0x00000000
shim_start_csr: before=0x0000790001e40006 asserted=0x0000790001e40007 started=0x0000790001e4080a
shim_start_ipc: ipcx=0x0000000000000000 ipcd=0x0000000000000000 isrx=0x0000000000000000 isrd=0x0000000000000000
firmware_copy_totals: iram=75152 dram=159472 ddr=465330
```

That proves firmware start does not immediately lock the host. No IPC response
was visible in the first short snapshot. Linux writes `IMRX = 0xFFFF0038`
during SST setup, so the next experiment should configure that interrupt mask
before start and poll IPC registers for longer.

The next driver revision records:

```text
shim_start_imrx before/configured
shim_start_ipc ipcx/ipcd/isrx/isrd/polls
```

and waits up to 1 second after releasing run-stall.

The IMRX/poll run still produced no IPC:

```text
shim_start_imrx: before=0x0000000000000000 configured=0x00000000ffff0038
shim_start_ipc: ipcx=0x0000000000000000 ipcd=0x0000000000000000 isrx=0x0000000000000000 isrd=0x0000000000000000 polls=100
```

But that run exposed a likely DCCM mistake. The driver wrote:

```text
dccm_config: ddr_base=0xc0000000 feature=0x00000001
```

Linux writes `ctx->ddr_base`, which is the physical DDR/IMR resource base.
For Terra that should be:

```text
0x20000000
```

The next attempt corrects the DCCM DDR base to `0x20000000`.

Correcting DCCM to the physical DDR base still produced no IPC:

```text
dccm_config: ddr_base=0x20000000 feature=0x00000001
shim_start_imrx: before=0x0000000000000000 configured=0x00000000ffff0038
shim_start_ipc: ipcx=0x0000000000000000 ipcd=0x0000000000000000 isrx=0x0000000000000000 isrd=0x0000000000000000 polls=100
```

The next change is to copy firmware payloads with explicit 32-bit MMIO stores,
matching Linux's `__iowrite32_copy()` behavior rather than generic `memcpy()`.

The 32-bit firmware-copy run produced the first firmware IPC:

```text
shim_start_ipc: ipcx=0x0000000000000000 ipcd=0xa000030100000026 isrx=0x0000000000000002 isrd=0x0000000000000000 polls=1
```

Decoded:

```text
IPCD busy bit: set
IPCD large bit: set
IPCD msg_id: 0x01
IPCD payload length: 0x26
ISRX busy interrupt: set
```

For this Intel SST IPC format, message ID `0x01` is firmware init complete.
Linux reads the large payload from mailbox receive offset `0x400`, so the next
driver report should snapshot `MBOX + 0x400`.

The first build with an automatic `MBOX + 0x400` report snapshot did not return
on telnet/FTP after reboot. Because we cannot yet distinguish a boot hang from
a Wi-Fi reconnect failure, the local tree was rolled back so ordinary reports
only read the known-safe mailbox base again. The receive mailbox should be
inspected next through an explicit controlled operation, not every diagnostic
read.

The controlled approach stores eight receive-mailbox words only inside
`reset+all+start`, after `IPCD` becomes non-zero. The normal report then prints
the stored values without re-reading `MBOX + 0x400`.

The first controlled mailbox run returned all `ffffffff`, but that was a driver
bug rather than useful hardware evidence. I had added `0x400` to the SHIM
mapping. Linux defines `mbox_recv_off = 0x400` relative to the mailbox block,
whose offset is `0x144000`. The corrected read maps:

```text
0x91000000 + 0x144000 + 0x400
```

and records `mbox_recv_status`.

The corrected controlled mailbox read succeeded:

```text
mbox_recv_status: 0x00000000
mbox_recv_words: 00000000 00000001 010b0202 2079614d 32203033 00363130 00000000 323a3631
```

This is the firmware init-complete payload. The next step is to acknowledge
the IPC the way Linux does: clear `ISRX.busy_interrupt`, write IPCD with busy
cleared, done set, and low payload set to `IPC_ACK_SUCCESS`.

The IPC ACK path succeeded:

```text
ipc_ack_status: 0x00000000
ipc_ack: isrx=0x0000000000000002 ipcd=0x6000030100000000 imrx=0x00000000ffff0038
ipc_post_ack: isrx=0x0000000000000000 ipcd=0x2000030100000000
```

That means the driver can now load the SST firmware, release the DSP, observe
the firmware init-complete IPC, read the large mailbox payload, and acknowledge
the interrupt without losing the machine.

At this point the firmware-loader phase is no longer the main unknown. The
next phase is ordinary Intel SST IPC: stream allocation, stream parameters,
SSP2 routing, and eventually PCM buffer exchange with Haiku.

The first explicit host-to-firmware IPC probe was added as:

```text
reset+all+start+version
```

That mode performs the known-good reset, firmware copy, DCCM config, DSP
start, firmware init mailbox read, and firmware init ACK. It then writes a
Linux-shaped large IPC command to the mailbox send area and rings `IPCX`.

The command used was a conservative `GET_FW_VERSION` probe:

```text
host_ipc_command: ipc_msg=0x01 dsp_cmd=0x04 task=3 pipe=0xff
host_ipc_header: ipcx_before=0x0000000000000000 ipcx_posted=0xb000130100000008
host_ipc_response: ipcd=0x9100130100040028 isrx=0x0000000000000003 isrd=0x0000000000000000 polls=1
host_ipc_ack: isrx=0x0000000000000003 ipcd=0x5100130100000000 imrx=0x00000000ffff0038
host_ipc_post_ack: isrx=0x0000000000000001 ipcd=0x1100130100000000
```

The firmware answered immediately and the driver acknowledged the response
without losing the machine. The response was a short firmware error rather
than a large version payload:

```text
result nibble: 0x1
low payload:   0x00040028
```

So the lesson is not that `GET_FW_VERSION` is the useful next command. The
lesson is stronger for bring-up: the normal IPC transport works in both
directions after firmware init. The next useful command should be one Linux
actually sends on the PCM path, starting with stream allocation or mixer/path
setup rather than another generic firmware query.

The first `reset+all+start+alloc` implementation did not reach the firmware.
It created the Haiku contiguous buffer but then reported:

```text
stream_test_area_status: 0x00000000
stream_test_map_status: 0xffffffff
host_ipc_status: 0xffffffff
```

That was a driver bug, not a DSP response. Haiku's `get_memory_map()` follows
the usual `B_OK` convention on this path; it does not return a positive entry
count. Treating `B_OK` as "less than one entry" aborted before the IPC was
posted.

After fixing that guard, the stream allocation IPC reached the firmware and
returned a short success response:

```text
host_ipc_status: 0x00000000
host_ipc_command: ipc_msg=0x01 dsp_cmd=0x02 task=3 pipe=0xff
host_ipc_header: ipcx_before=0x0000000000000000 ipcx_posted=0xb00013010000006c
host_ipc_response: ipcd=0x9000130100000000 isrx=0x0000000000000003 isrd=0x0000000000000000 polls=1
host_ipc_ack: isrx=0x0000000000000003 ipcd=0x5000130100000000 imrx=0x00000000ffff0038
host_ipc_post_ack: isrx=0x0000000000000001 ipcd=0x1000130100000000
stream_test_area_status: 0x00000000
stream_test_map_status: 0x00000000
stream_test_buffer: phys=0x01397000 size=24576 fragment=6144 timestamp=0xff344850 alloc_payload=100
```

Decoded:

```text
IPCX payload length: 0x6c, which is 8-byte DSP header + 100-byte alloc payload
IPCD result nibble: 0x0
Response type: short success
```

The send mailbox also shows the expected Linux-style allocation header:

```text
lpe_mbox_snapshot: 000090ff 00640002 01000001 01397000 00006000 ...
```

That decodes as:

```text
DSP header: module index 0xff, pipe 0x90, command 0x0002, payload length 0x0064
Alloc params: PCM codec, playback, one scatter/gather entry
Ring buffer: physical 0x01397000, size 0x6000
```

This is an important line in the sand. The Intel SST firmware now accepts a
Haiku-provided PCM playback stream allocation. The next missing pieces are
stream start/stop handling, period/asynchronous IPC handling, SST mixer/path
setup, SSP2 routing, and RT5650 codec output routing.

The next diagnostic mode being added is:

```text
reset+all+start+alloc+run
```

Linux's `sst_start_stream()` posts `IPC_IA_START_STREAM_MRFLD` as a large
IPC with an 8-byte DSP header and a 16-bit zero payload. Unlike stream
allocation, Linux marks this as synchronous and does not request a command
response. The Haiku diagnostic mirrors that by clearing the response-required
bit while still polling briefly so immediate asynchronous firmware events can
be observed.

The first `reset+all+start+alloc+run` probe completed without losing the
machine:

```text
firmware_copy_flags: 0xd8000007
host_ipc_status: 0x00000000
host_ipc_command: ipc_msg=0x01 dsp_cmd=0x06 task=3 pipe=0xff
host_ipc_header: ipcx_before=0x700013010000006c ipcx_posted=0xa00013010000000a
host_ipc_response: ipcd=0x1000130100000000 isrx=0x0000000000000001 isrd=0x0000000000000000 polls=100
stream_test_buffer: phys=0x013a7000 size=24576 fragment=6144 timestamp=0xff344850 alloc_payload=100
lpe_shim_snapshot: ... 0000000a 60001301
lpe_mbox_snapshot: 000090ff 00020006 00000000 013a7000 00006000 ...
```

Decoded:

```text
Start payload length: 0x0a, which is 8-byte DSP header + 16-bit zero payload
IPCX after firmware consumed command: 0x600013010000000a
No immediate DSP-to-host busy response appeared during the 1-second poll
```

That matches Linux's expectation for `START_STREAM_MRFLD`: the command is
posted synchronously without requesting a command response. This does not yet
prove audio output because the SST mixer/path controls, SSP2 backend routing,
and RT5650 analog output route are still missing. It does prove that the DSP
accepts the allocated stream and the start-stream command without an immediate
firmware error.

The next diagnostic mode is:

```text
reset+all+start+ssp
```

This sends Linux's `SBA_HW_SET_SSP` command for `ssp2-port` as a blocked
SST byte-stream command:

```text
IPC message: IPC_CMD
Task:        SST_TASK_SBA
Command:     SBA_HW_SET_SSP
SSP target:  SSP_CODEC, which Linux maps from "ssp2-port"
Format:      24-bit slots, 4 slots, 48 kHz
Slot map:    active TX/RX slots 0-3
PCM mode:    network-mode PCM, matching DSP_B/TDM style backend use
```

This is still DSP-side routing. The RT5650 codec route remains separate.

The first SSP2 diagnostic succeeded:

```text
firmware_copy_flags: 0xc4000007
host_ipc_status: 0x00000000
host_ipc_header: ipcx_before=0x0000000000000000 ipcx_posted=0xb00011010000001a
host_ipc_response: ipcd=0x9000110100000000 isrx=0x0000000000000003 isrd=0x0000000000000000 polls=1
host_ipc_ack: isrx=0x0000000000000003 ipcd=0x5000110100000000 imrx=0x00000000ffff0038
host_ipc_post_ack: isrx=0x0000000000000001 ipcd=0x1000110100000000
lpe_ssp2_snapshot: 83d003b7 41301dc3 0020f0fc 00000000 ...
lpe_mbox_snapshot: ffffffff 00120075 00030003 ff0f0918 0003ff0f 00010001 ...
```

Decoded:

```text
IPCX message: IPC_CMD, task 1/SBA, private ID 1, payload length 0x1a
DSP command: SBA_HW_SET_SSP, payload length 0x12
SSP command body: SSP_CODEC, switch on, slot-mode 0x0918, TX/RX map 0xff0f
IPCD result nibble: 0x0
```

The report line in this run still printed the default media task/pipe labels,
but the IPCX value and mailbox payload decode as the SBA SSP command above.
The local diagnostic report was fixed after this run so future reports preserve
the actual IPC message, task, and pipe for the last command.

The combined DSP-side path also completed:

```text
firmware_copy_flags: 0xdc000007
host_ipc_status: 0x00000000
host_ipc_command: ipc_msg=0x01 dsp_cmd=0x06 task=3 pipe=0x90
host_ipc_header: ipcx_before=0x700013010000006c ipcx_posted=0xa00013010000000a
host_ipc_response: ipcd=0x1000130100000000 isrx=0x0000000000000001 isrd=0x0000000000000000 polls=100
stream_test_buffer: phys=0x01392000 size=24576 fragment=6144 timestamp=0xff344850 alloc_payload=100
lpe_ssp2_snapshot: 83d003b7 41301dc3 0020f0fc 00000000 ... 00010004 0000000f 0000000f 80000003
lpe_mbox_snapshot: 000090ff 00020006 00000000 01392000 00006000 ...
```

This run did:

```text
1. firmware reset/copy/start/init ACK
2. SSP2 codec-port setup accepted by the DSP
3. media1 playback stream allocation accepted by the DSP
4. media1 playback stream start posted and consumed by the DSP
```

No immediate firmware error or underrun appeared during the one-second
observation window. This means the remaining silence is increasingly likely
to be in the higher-level routing: SST switch/mixer/path controls and RT5650
analog output configuration.

The next DSP routing diagnostic is:

```text
reset+all+start+ssp+route
```

It sends three Linux-style `SBA_SET_SWM` switch-matrix commands:

```text
media0_out <= media1_in
codec_out0 <= pcm0_in
codec_out1 <= pcm0_in
```

Reasoning from Linux's DAPM graph:

```text
Headset Playback -> media1_in
media1_in -> media0_out mix 0
media0_out -> pcm0_in
pcm0_in -> codec_out0 mix 0
pcm0_in -> codec_out1 mix 0
codec_out0/codec_out1 -> ssp2 Tx
ssp2 Tx -> RT5650 AIF1 Playback
```

This still does not program the RT5650 analog speaker/headphone path. It only
builds the DSP-side route toward the already-confirmed `ssp2-port` backend.

The route-only DSP diagnostic succeeded:

```text
firmware_copy_flags: 0xc6000007
host_ipc_status: 0x00000000
host_ipc_command: ipc_msg=0x01 dsp_cmd=0x72 task=1 pipe=0x00
host_ipc_header: ipcx_before=0x7000110100000014 ipcx_posted=0xb000110100000014
host_ipc_response: ipcd=0x9000110100000000 isrx=0x0000000000000003 isrd=0x0000000000000000 polls=1
lpe_mbox_snapshot: ffffffff 000c0072 ffff03ff 00010003 ffff8dff 00010001 ...
```

Decoded final command:

```text
SBA_SET_SWM, task SBA
output: codec_out1, location 0x03ff, module 0xffff
switch: on
input: pcm0_in, location 0x8dff, module 0xffff
IPCD result nibble: 0x0
```

Because the helper stops the route sequence on the first error, this also
means the preceding `media0_out <= media1_in` and `codec_out0 <= pcm0_in`
switch-matrix commands were accepted.

The first full route plus stream-start attempt appears to have hard locked the
target:

```text
reset+all+start+ssp+route+alloc+run
```

The telnet connection was forcibly closed while running the command, and after
that:

```text
ping 192.168.250.3: no response
telnet 192.168.250.3: down
ftp 192.168.250.3: down
ARP entry for .3: absent
```

Treat that exact full-chain mode as unsafe until it is split further. The safe
milestones immediately before it were:

```text
reset+all+start+ssp
reset+all+start+ssp+route
reset+all+start+alloc+run
```

The likely danger zone is therefore not firmware boot, SSP setup, route setup,
or unrouted stream start in isolation. It is the moment the routed playback
stream is actually started, which may engage SSP/DMA/codec clocks with an
incomplete route or incomplete runtime-control state.

The next mitigation is to keep the DSP-to-host busy interrupt masked during
the routed start diagnostic and poll/ack IPCD manually. Once the route is live,
the firmware may generate period-elapsed or underrun messages immediately.
Without a real Haiku interrupt handler, leaving that interrupt unmasked could
turn a useful diagnostic into an interrupt storm.

The masked/polled full-chain retry survived:

```text
firmware_copy_flags: 0xde000007
host_ipc_status: 0x00000000
host_ipc_command: ipc_msg=0x01 dsp_cmd=0x06 task=3 pipe=0x90
host_ipc_header: ipcx_before=0x700013010000006c ipcx_posted=0xa00013010000000a
host_ipc_response: ipcd=0x1000130100000000 isrx=0x0000000000000001 isrd=0x0000000000000000 polls=100
stream_test_buffer: phys=0x013a7000 size=24576 fragment=6144 timestamp=0xff344850 alloc_payload=100
lpe_shim_snapshot: ... ffff003a ...
lpe_ssp2_snapshot: 83d003b7 41301dc3 0020f0fc 00000000 ... 00010004 0000000f 0000000f 80000003
lpe_mbox_snapshot: 000090ff 00020006 00000000 013a7000 00006000 ...
```

The key difference from the apparent hang is that `IMRX` now keeps the
DSP-to-host busy interrupt masked during the start-stream observation window:

```text
IMRX: 0xffff003a
```

This strongly suggests the prior lock was not caused by the route or stream
start IPC being rejected. It was more likely caused by leaving DSP-to-host
interrupt delivery enabled without a real Haiku interrupt handler once the
stream became routed and active.

DSP-side playback bring-up now has these working pieces:

```text
1. firmware reset/copy/start/init ACK
2. SSP2 codec-port setup
3. switch-matrix route toward codec_out0/codec_out1
4. media1 playback stream allocation
5. media1 playback stream start, with DSP busy interrupt masked
```

The next missing side is RT5650 codec programming: AIF1 format, clocks, mixer
routes, output power, and speaker/headphone enable.

One more silence source was found in the diagnostic path itself: the SST test
stream buffer was still being filled with zeroes. That was the right thing
while proving the firmware and IPC path, but it means the `alloc+run` tests
could not produce audible output even with a perfect RT5650 route.

The local `terra_sound` diagnostic now fills the allocated playback ring with
a simple 48 kHz stereo S24_LE square-wave test signal:

```text
sample container: 32-bit little-endian S24_LE
channels:         2
sample rate:      48000
tone:             261.63 Hz square wave
buffer size:      24576 bytes
period size:      6144 bytes
```

The next helper for the codec side is:

```text
tools/haiku/terra_rt5650_setup.cpp
```

It mirrors the Linux/ChromeOS RT5650 setup as raw I2C register writes first,
so codec experiments remain reversible userland operations:

```text
/boot/home/terra_rt5650_setup --setup-pll-mclk
```

The Linux-derived writes include:

```text
RT5650 common init:
  0xf6 = 0x0100
  0x63 = 0x0002
  0xdd = 0x6728
  0x8a = 0x0120

AIF1 / SSP2 format:
  I2S1_SDP mask 0x8133 value 0x8123
  TDM_CTRL_1 mask 0x8ff0 value 0x85a0
  ADDA_CLK1 mask 0x7000 value 0x1000

ASRC:
  ASRC_2 mask 0xffff value 0x1111
  ASRC_1 mask 0x0f08 value 0x0f08

PLL1 from Linux's rl6231 preset:
  input:  19200000 Hz
  output: 24576000 Hz
  m=3, n=30, k=3
  PLL_CTRL1 = 0x0f03
  PLL_CTRL2 = 0x3000
  GLB_CLK selects PLL1 as sysclk
```

The clocking caveat is important: Linux also enables and rates the platform
MCLK at 19.2 MHz before relying on PLL1. We have not yet implemented Haiku
control of that platform clock. If the Linux-like `--setup-pll-mclk` path
does not produce sound, the next fallback experiment is:

```text
/boot/home/terra_rt5650_setup --setup-rcclk
```

That keeps the same AIF1/TDM/ASRC/speaker route but selects the codec RC clock
as sysclk. It is not the final Linux-equivalent solution, but it lets us
separate "codec route is wrong" from "platform MCLK is not enabled yet".

The first target run after adding the helper and tone-buffer change rebooted
cleanly and Wi-Fi returned immediately:

```text
uptime after reconnect: up 0:00
telnet: reachable
ftp: reachable
```

The Linux-like codec setup saw the expected RT5650 identity and changed the
key registers as follows:

```text
vendor_id1=0x10ec device_id=0x6419

SPK_VOL:       0xc8c8 -> 0x0808
STO_DAC_MIXER: 0x5656 -> 0x1616
SPK_L_MIXER:   0x003e -> 0x003c
SPK_R_MIXER:   0x003e -> 0x003c
SPO_MIXER:     0xf807 -> 0x5802
PWR_DIG1:      0x0300 -> 0x9b01
PWR_DIG2:      0x0000 -> 0x0e00
PWR_ANLG1:     0x00c2 -> 0xe81a
PWR_ANLG2:     0x0000 -> 0x0200
PWR_MIXER:     0x0000 -> 0x3002
PWR_VOL:       0x0000 -> 0xc000
I2S1_SDP:      0x8000 -> 0x8123
TDM_CTRL_1:    0x00f0 -> 0x85a0
GLB_CLK:       0x0000 -> 0x4000
PLL_CTRL1:     0x0000 -> 0x0f03
PLL_CTRL2:     0x0000 -> 0x3000
ASRC_1:        0x0000 -> 0x0f08
ASRC_2:        0x0000 -> 0x1111
ASRC_4:        0x0000 -> 0x0120
0xf6:          0x05f0 -> 0x0100
0xdd:          0x6724 -> 0x6728
```

One detail worth keeping: `ADDA_CLK1` read back as `0x1110` before setup, not
the Linux reg-default table's `0x7770`, and the pre-divider update left it at
`0x1110`. The relevant mask is already at the desired divide-by-2 setting.

After codec setup, the full DSP-side path with the rebuilt tone-buffer driver
survived again:

```text
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  reset+all+start+ssp+route+alloc+run

firmware_copy_status: 0x00000000
firmware_copy_flags: 0xde000007
host_ipc_status: 0x00000000
host_ipc_command: ipc_msg=0x01 dsp_cmd=0x06 task=3 pipe=0x90
host_ipc_header: ipcx_before=0x700013010000006c ipcx_posted=0xa00013010000000a
host_ipc_response: ipcd=0x1000130100000000 isrx=0x0000000000000001 isrd=0x0000000000000000 polls=100
stream_test_buffer: phys=0x013a7000 size=24576 fragment=6144 timestamp=0xff344850 alloc_payload=100
lpe_shim_snapshot: ... ffff003a ...
lpe_ssp2_snapshot: 83d003b7 41301dc3 0020f0fc ... 00010004 0000000f 0000000f 80000002
lpe_mbox_snapshot: 000090ff 00020006 00000000 013a7000 00006000 ...
```

At this point the software-visible chain is:

```text
1. RT5650 visible and programmed over I2C
2. RT5650 AIF1 set to DSP_B, inverted BCLK, codec-slave, 24-bit
3. RT5650 TDM set to 4 slots, 24-bit
4. RT5650 speaker DAC, mixer, SPKVOL, and SPOL/SPOR route opened
5. SST firmware loaded and initialized
6. SSP2 configured by firmware
7. SST switch-matrix routes enabled
8. Playback stream allocated
9. Playback stream started with a non-zero 1 kHz test buffer
```

Audible output still needs human confirmation because the telnet-side report
cannot tell whether the Chromebook speakers produced the tone. If there is no
tone, the next likely branch is clocking rather than IPC: either the platform
MCLK is not enabled on Haiku, or the RT5650 needs a BCLK/RC-clock fallback
experiment before we implement proper platform-clock control.

The headphone-jack loopback test needs one more codec path beyond the speaker
route above. Linux routes headphone playback through:

```text
DAC L1/R1 -> HPOVOL MIXL/R -> HPOVOL -> HPO MIX -> HP amp -> HPOL/HPOR
```

The local RT5650 helper now opens that path too:

```text
HP_VOL:        unmute left/right, preserving the volume code
HPOMIXL_CTRL:  enable DAC1 into HPOVOL MIXL
HPOMIXR_CTRL:  enable DAC1 into HPOVOL MIXR
HPO_MIXER:     enable DAC1 and HPOVOL into HPO MIX
PWR_VOL:       power headphone volume mixers
PWR_MIXER:     power headphone output mixers and LDO2
DEPOP_M1/M2/M3 and CHARGE_PUMP: RT5650 public headphone amp bring-up
PWR_ANLG1:     power HP L/R
```

Linux's headphone amp sequence also writes a few RT5650 private registers.
Those are intentionally skipped in the helper until we implement and verify
the private-register access protocol. The public-register sequence is still
useful for proving whether the jack path can emit the middle C diagnostic.

The first direct headphone-jack-to-microphone loopback test did not detect the
middle C diagnostic after the Linux-like PLL/MCLK setup. The codec and DSP
reports were still healthy:

```text
RT5650 headphone route after setup:
  HP_VOL:        0xc8c8 -> 0x0808
  HPOMIXL_CTRL:  0x001f -> 0x001e
  HPOMIXR_CTRL:  0x001f -> 0x001e
  HPO_MIXER:     0x6000 -> 0x0000
  PWR_MIXER:     0x3002 -> 0x30c2
  PWR_VOL:       0xc000 -> 0xcc00
  DEPOP_M1:      0x0004 -> 0x001d
  DEPOP_M2:      0x1100 -> 0x1140
  DEPOP_M3:      0x0646 -> 0x0737
  CHARGE_PUMP:   0x0c06 -> 0x0e06
  PWR_ANLG1:     0xe81a -> 0xe8da

SST status:
  firmware_copy_status: 0x00000000
  host_ipc_status:      0x00000000
  final command:        START_STREAM on media1 playback
```

The local microphone detector after that run showed no loopback tone:

```text
rms:                 0.000037
target_261_63_amp:   0.000000
best_200_340_hz:     300.00 amp=0.000001
middle_c_detected:   no
```

The follow-up RC-clock fallback is now suspicious. The RT5650 setup completed
and produced the expected public-register state:

```text
GLB_CLK:       0x0000 -> 0x8000
PLL_CTRL1:     0x0000
PLL_CTRL2:     0x0000
HP_VOL:        0xc8c8 -> 0x0808
HPOMIXL_CTRL:  0x001f -> 0x001e
HPOMIXR_CTRL:  0x001f -> 0x001e
HPO_MIXER:     0x6000 -> 0x0000
PWR_ANLG1:     0x00c2 -> 0xe8da
PWR_MIXER:     0x0000 -> 0x30c2
PWR_VOL:       0x0000 -> 0xcc00
```

But the box disappeared from the network before the SST playback command could
be observed:

```text
ping 192.168.250.3:   no response
telnet port 23:       down
ftp port 21:          down
ARP entry for .3:     absent
```

Treat `--setup-rcclk` as unsafe until retested from a clean boot with smaller
steps. The RC-clock change itself may not be the only cause, but the timing is
close enough that it should not be the next default experiment.

The EC thread later believed it had caused the hard lock while experimenting
with an IRQ, so the audio-side PLL/MCLK path was retried quickly from a fresh
boot with the direct headphone-to-microphone cable still connected. The target
stayed up.

The retry sequence was:

```text
/boot/home/terra_rt5650_setup --setup-pll-mclk
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  reset+all+start+ssp+route+alloc+run
```

The RT5650 public headphone path again reached the expected state:

```text
HP_VOL:        0xc8c8 -> 0x0808
HPOMIXL_CTRL:  0x001f -> 0x001e
HPOMIXR_CTRL:  0x001f -> 0x001e
HPO_MIXER:     0x6000 -> 0x0000
PWR_ANLG1:     0x00c2 -> 0xe8da
PWR_ANLG2:     0x0000 -> 0x0200
PWR_MIXER:     0x0000 -> 0x30c2
PWR_VOL:       0x0000 -> 0xcc00
GLB_CLK:       0x0000 -> 0x4000
PLL_CTRL1:     0x0000 -> 0x0f03
PLL_CTRL2:     0x0000 -> 0x3000
```

The SST path again reported success:

```text
firmware_copy_status: 0x00000000
host_ipc_status:      0x00000000
host_ipc_command:     ipc_msg=0x01 dsp_cmd=0x06 task=3 pipe=0x90
stream_test_buffer:   phys=0x0148a000 size=24576 fragment=6144
```

The local microphone detector was started immediately after the stream-start
command was sent, not after a long delay. It still saw no middle C:

```text
rms:                 0.000038
max_abs:             0.000183
target_261_63_amp:   0.000000
best_200_340_hz:     300.00 amp=0.000001
middle_c_detected:   no
```

That narrows the silence. The easy public RT5650 headphone route and the
previously proven SST IPC path are not enough. Likely next branches:

```text
1. RT5650 private-register headphone/depop writes are required.
2. The platform MCLK is not actually enabled, so PLL1 is configured but not
   clocked.
3. The DSP route starts but does not really drain the ring buffer without
   additional SST runtime controls or pointer/period handling.
```

The RC-clock fallback was retried after the EC thread believed it owned the
previous hard lock. The codec setup again completed and reached the expected
register state:

```text
GLB_CLK:       0x0000 -> 0x8000
PLL_CTRL1:     0x0000
PLL_CTRL2:     0x0000
HP_VOL:        0xc8c8 -> 0x0808
HPOMIXL_CTRL:  0x001f -> 0x001e
HPOMIXR_CTRL:  0x001f -> 0x001e
HPO_MIXER:     0x6000 -> 0x0000
PWR_ANLG1:     0x00c2 -> 0xe8da
PWR_MIXER:     0x0000 -> 0x30c2
PWR_VOL:       0x0000 -> 0xcc00
```

However, after the helper returned to the shell prompt, the subsequent SST
playback command did not produce its normal acceptance line, and the machine
then disappeared from the network:

```text
expected but not seen:
  firmware copy request accepted: ...

afterward:
  ping 192.168.250.3: no response
  telnet port 23:     down
  ftp port 21:        down
```

This makes the RC-clock path suspicious again, independent of the earlier EC
IRQ experiment. The user later confirmed that EC work had stopped before this
second RC-clock crash, so this result should be treated as audio-owned rather
than ambiguous.

Avoid `--setup-rcclk` for now. The safer audio-side path is
`--setup-pll-mclk`, which survives reliably but still produces no detected
loopback tone.

Project coordination note:

```text
Do not continue EC experiments until the audio bring-up path is stable.
The current unstable operation is the RT5650 RC-clock fallback setup.
```

Hardening pass 1:

```text
tools/haiku/terra_rt5650_setup.cpp now refuses --setup-rcclk unless the
caller also passes --unsafe-allow-rcclk.
```

This makes the crash-prone clock fallback difficult to trigger accidentally
during ordinary sound bring-up.

Hardening pass 2:

```text
tools/haiku/terra_sst_firmware_copy.cpp now accepts tone, middle-c, and
safe-tone as aliases for the stable diagnostic playback path:

reset+all+start+ssp+route+alloc+run
```

Use that alias with the stable codec setup:

```text
/boot/home/terra_rt5650_setup --setup-pll-mclk
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  tone
```

## Target Commands

Use `plink` from this Windows host:

```powershell
@'
user
[credential redacted from repository notes]
listdev
grep -i -E 'audio|sound|hda|i2s|sst|sof|codec|realtek|rt56|alc|cras|2284' /boot/system/var/log/syslog
ls -l /dev/audio /dev/sound /dev/mixer 2>/dev/null
exit
'@ | plink -telnet -batch 192.168.250.3
```

If Haiku has ACPI inspection tools installed, also capture ACPI IDs around the
codec and audio controller before writing register-level code.

## Current Decision

Keep the installed driver diagnostic until the SST firmware loader and SSP2
PCM transport are implemented.

The codec, ACPI nodes, and LPE MMIO resources are now confirmed on hardware.
The remaining sound work is not an HDA problem; it is the Intel Atom SST/LPE
firmware, mailbox, DMA, SSP2, and RT5650 routing path used by Linux and
ChromeOS.

## 2026-07-27: R72 SSP2 RXD baseline

An owner-only build added read-only SSP2 RXD sampling to the existing
1,024-round physical-pin report. The target-native strict build passed, the
owner was installed with a timestamped backup, and the R72 codec driver hash
remained unchanged.

The first post-reboot producer pass did not reach hardware because firmware
runtime was zero. It was not counted as an RXD result. One guarded `safe-load`
then returned status zero. The single loaded pass reached runtime state 5 and
completed 200 callbacks and 48,000 frames.

The in-tone report showed:

```text
nonzero bytes                 960
ring bytes                  96960
hardware bytes              95040
period interrupts             101
underruns                       0
unknown interrupts              0
clk                   0x03 / 511
frame sync            0x03 /  16
TXD                   0x03 / 330
RXD                   0x01 /   0
MCLK                  0x03 / 559
```

The exact two-period, 1,920-byte firmware depth remained intact. The machine
did not panic, enter the debugger, or lock, and Telnet remained reachable.
Evidence is retained in:

```text
out/playback-evidence/20260727_rxd_activity_loaded_pass2/telnet.txt
```

RXD staying low is the playback-only baseline, not proof of a codec failure.
The codec still has `TDM_CTRL2 = 0x0000`, which places the unpowered IF_ADC1
capture source first. Linux defines `TDM_CTRL2[4:0] = 12` as the
`DAC_REF/IF_ADC1/IF_ADC2/Null` order. That supported source is the next narrow
codec diagnostic, provided the full register is saved, the masked write is
verified, and the exact original value is restored on every exit.

## 2026-08-09: Hardware-mixer bypass candidate

Known-good Linux and Windows speaker playback rules out the earlier physical
speaker diagnosis. A renewed Linux comparison found that Haiku's three SST
gain values, all active-low RT5650 speaker-mixer switches, speaker volume,
speaker output mixer, class-D ratio, and DAPM power state already match the
Terra UCM and codec driver. The absence of `multi_audio` mixer controls does
not mute this fixed route because the driver programs it directly.

R83 source now contains a serialized codec-local diagnostic that routes the
800 Hz haptic source through Stereo DAC MIXR and DAC R1 directly to SPOL. This
bypasses SPK MIXL and SPKVOL L without changing SST, DMA, firmware, or the
class-D/output-pin boundary. The host register model passed the exact route,
2.26-second bound, I2C ownership, and complete register-restore checks.

No R83 target artifact was built, installed, or executed. The target remained
on R82 because FTP data transfer timed out and target-initiated HTTP and raw
TCP staging could not reach the workstation. sshd was intentionally not used.

/* end of audio_probe_notes.md */

## Static analysis pass, 2026-05-16

Ran Cppcheck 2.20 from the official Windows package against the active Terra
sound driver and Haiku-side helper tools.

Profile used:

    cppcheck --enable=all --inconclusive --check-level=exhaustive --std=c++11 \
        --platform=unix64 --force --inline-suppr --error-exitcode=2

The local Windows lint run uses a temporary Haiku shim header for B_PRI* printf
format macros because the real Haiku headers are not available to Cppcheck here.

Reasonable suppressions kept in the lint command:

    missingIncludeSystem
        Haiku system headers are not available in this Windows checkout.

    constParameterCallback
        Haiku driver hooks use fixed void* callback signatures. Changing them
        for local const-correctness would fight the module ABI.

    constVariablePointer
        Several receive-mailbox mappings are volatile MMIO pointers. The current
        map_physical_memory style keeps the native Haiku mapping idiom instead
        of adding extra temporary pointer plumbing only to satisfy the linter.

    ctuOneDefinitionRuleViolation
        The helper tool and kernel driver are separate link products. They both
        describe the same control request layout for the private diagnostic
        protocol, and Cppcheck's cross-translation-unit pass sees that as one
        program. A shared ABI header would be a cleaner long-term follow-up.

    checkersReport
        Cppcheck informational footer only.

Code changes from this pass:

    * Converted old-style pointer casts in TerraSound.cpp to explicit C++ casts.
    * Added an inline Cppcheck suppression for rt5650_write(), which is kept as
      a staged codec-write helper even though the current integrated driver path
      still uses the external setup utility for codec programming.
    * Earlier helper fixes remain in place for narrower variable scope and safer
      C++ casts in the Haiku-side diagnostic utilities.

Result:

    Cppcheck completed cleanly with error-exitcode enabled.

## MSYS2 strict compile pass, 2026-05-16

Ran a second validation pass through the local MSYS2 toolchain at C:\msys64.
This was a syntax-only compile gate rather than a Haiku link, because the local
machine does not have Haiku kernel headers or the Haiku kernel build environment.

Compiler gates used:

    g++ 15.2.0 helper tools:
        -std=gnu++11 -fsyntax-only -Wall -Wextra -Wpedantic -Wconversion
        -Wsign-conversion -Wshadow -Wcast-align=strict -Wold-style-cast
        -Wzero-as-null-pointer-constant -Wformat=2 -Wformat-overflow=2
        -Wformat-truncation=2 -Wduplicated-cond -Wduplicated-branches
        -Wlogical-op -Wnull-dereference -Wuseless-cast -Werror

    g++ 15.2.0 TerraSound.cpp:
        Same warning set, with a temporary Haiku kernel compatibility shim.

    clang++ helper tools:
        -std=gnu++11 -fsyntax-only -Weverything -Werror, with only C++98/older
        compatibility noise, padding noise, disabled macro expansion noise, and
        Clang's experimental unsafe-buffer warning disabled.

    clang++ TerraSound.cpp:
        Same Clang gate plus the temporary Haiku shim. The driver gate also
        disables missing-variable-declarations because Haiku requires exported
        module symbols such as api_version.

Code changes from this pass:

    * Converted remaining old-style casts in TerraSound.cpp.
    * Changed diagnostic status globals from uint32 to status_t so negative
      Haiku errors are not silently stored as unsigned values.
    * Added explicit report conversion through status_to_report_word() where
      the legacy diagnostic text intentionally prints status values in hex.
    * Added volatile-preserving MMIO mapping helpers, avoiding pointer-to-pointer
      casts that discard volatile qualification.
    * Added explicit little-endian helpers for firmware and mailbox word writes,
      replacing alignment-sensitive uint8* to uint32* casts.
    * Added explicit extern "C" prototypes for exported Haiku driver entry
      points so Clang can verify their declarations.
    * Typed the LPE numeric constants as unsigned constants.
    * Marked the staged rt5650_write() helper as intentionally unused for GCC and
      Clang while keeping the Cppcheck suppression.
    * Reworked the legacy device_attr initializers to avoid C++20 designated
      initializer syntax.

Result:

    GCC strict syntax-only compile: clean.
    Clang -Weverything syntax-only compile: clean with the suppressions above.
    Cppcheck exhaustive pass rerun after these edits: clean.

## Target Haiku strict build pass, 2026-05-16

Built on the C202S Haiku target at 192.168.250.3 using the installed Haiku
compiler:

    gcc/g++ 13.3.0, hrev59642

The standalone target has /bin/jam, but not the Haiku source-tree Jam rules in
this small build workspace. Running the local driver Jamfile directly produced
unknown-rule errors for SubDir, UsePrivateKernelHeaders, UsePrivateHeaders, and
KernelAddon. The target build therefore used direct compiler/link commands.

Helper tools were built with:

    -std=gnu++11 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion
    -Wshadow -Wcast-align=strict -Wold-style-cast
    -Wzero-as-null-pointer-constant -Wformat=2 -Wformat-overflow=2
    -Wformat-truncation=2 -Wduplicated-cond -Wduplicated-branches
    -Wlogical-op -Wnull-dereference -Wuseless-cast -Werror

TerraSound.cpp was compiled against the target's real Haiku private headers with
the same warning set, plus:

    -D_KERNEL_MODE=1
    -isystem /boot/system/develop/headers/private/kernel
    -isystem /boot/system/develop/headers/private/shared
    -isystem /boot/system/develop/headers/private/drivers
    -isystem /boot/system/develop/headers/private/i2c
    -isystem /boot/system/develop/headers/private/bus_managers
    -isystem /boot/system/develop/headers/private/system

The driver was linked directly as a kernel add-on shaped ELF shared object:

    g++ -nostdlib -shared -o terra_sound TerraSound.o

Target-specific fixes from this pass:

    * Converted remaining old-style casts in terra_rt5650_setup.cpp and
      terra_i2c_codec_probe.cpp.
    * Removed the alignment-sensitive request-buffer cast in
      terra_sst_firmware_copy.cpp by keeping the malloc result as void* before
      deriving both the typed request pointer and byte pointer.
    * Restored compatibility with Haiku's real device_attr union without using
      C++20 designated initializers by constructing string attributes through a
      helper function.
    * Filled the trailing device_hooks entries used by Haiku's legacy driver ABI.
    * Filled the trailing suspend/resume entries used by Haiku's
      driver_module_info.
    * Made build_report() reject undersized destination buffers before calling
      snprintf(), satisfying GCC's full object-build format-truncation analysis.

Install result on the target:

    /boot/home/config/non-packaged/add-ons/kernel/drivers/bin/terra_sound
        strict-built add-on, 36856 bytes

    /boot/home/config/non-packaged/add-ons/kernel/drivers/bin/terra_sound.prev-strict
        previous installed add-on backup, 33195 bytes

    /boot/home/config/non-packaged/add-ons/kernel/drivers/dev/audio/terra_sound/0
        symlink to ../../../bin/terra_sound

    /boot/home/terra_rt5650_setup
    /boot/home/terra_sst_firmware_copy
    /boot/home/terra_i2c_codec_probe
        strict-built helper tools

Operational note:

    The interactive Haiku shell may prompt on plain cp overwrites. Use /bin/cp -f
    for non-interactive installs over telnet; otherwise plink appears to hang
    while cp waits for confirmation.

## 2026-05-17 KDL: firmware write buffer was user memory

A photographed KDL showed `terra_sst_firmware_copy` faulting in `read_uint32_le()` through `copy_firmware_block()`, `copy_sst_firmware_image()`, and `legacy_write()`.

That is a useful distinction from the SST hardware lockups. The crash happened while parsing the firmware image passed through the device write path, before the block payload was safely owned by the kernel. Haiku legacy driver writes can hand the driver a caller-address-space buffer; directly walking that pointer from kernel mode can fault.

Hardening applied locally:

- `legacy_write()` now copies the small `terra_sst_copy_request` header with `user_memcpy()` before reading fields.
- The firmware size is validated before allocation.
- The firmware payload is copied into a kernel-owned heap buffer with `user_memcpy()`.
- SST firmware parsing and block copying now run only against that kernel-owned buffer.
- SST diagnostic IPC acknowledgements keep the busy interrupt masked. Linux unmasks it because Linux has a real SST IRQ handler; this diagnostic driver polls manually and should not expose the system to an unhandled LPE interrupt storm.

Next target build should include both the user-buffer fix and the masked-busy-IRQ diagnostic IPC path before another `alloc` or `tone` attempt.

## 2026-05-17 Repeat KDL after user-copy hardening attempt

A second photographed KDL during `terra_route_probe.sh` still faults in:

- `read_uint32_le()`
- `copy_firmware_block()`
- `copy_sst_firmware_image()`
- `legacy_write()`

This means the first user-buffer hardening pass was not enough. Either the installed image did not contain the intended fix, or the driver is still passing an invalid firmware block pointer into `copy_firmware_block()` after the kernel copy.

Important safety conclusion:

- Do not run another firmware-copy probe until the firmware parser has stronger internal bounds checks at every payload read site.
- `copy_firmware_block()` must validate source pointer, block type, RAM offset, block size, and chunk progress before calling `read_uint32_le()`.
- The parser should avoid direct packed-struct pointer walks over firmware bytes where practical. Read firmware headers through explicit little-endian helper functions with checked offsets instead.

## 2026-05-17 Stronger user-memory parser hardening

After the repeat KDL, the firmware write path was hardened again.

The first hardening copied the whole firmware image into kernel heap before parsing. That should have been safer than the original direct dereference, but the repeat KDL showed the driver still reached `read_uint32_le()` with a bad source pointer during block copy.

The second hardening changes the model:

- `legacy_write()` copies only the small request header directly.
- `copy_sst_firmware_image()` now treats the firmware payload pointer as user memory for its entire lifetime.
- Firmware signatures and 32-bit header fields are fetched through checked helpers using `user_memcpy()`.
- `copy_firmware_block()` receives the firmware base plus a checked payload offset rather than a raw payload pointer.
- Each firmware dword is copied from user memory into a four-byte stack buffer through `user_memcpy()` before `read_uint32_le()` is called.

This should convert bad firmware/user-buffer access into `B_BAD_ADDRESS` or `B_BAD_VALUE` rather than a kernel page fault. Do not retry the firmware copy until this version has been built, installed, and loaded after reboot.

## 2026-05-17 firmware-copy KDL hardening note

The repeated KDL photos point at the same area: `read_uint32_le()` called
from `copy_firmware_block()` during a firmware-copy write. That means the
failure is happening before the tone path is the interesting part.

The next safety pass adds a visible driver build tag and a `dry-run` /
`parse-only` firmware request mode. Dry-run is intentionally boring: it
parses the firmware request and records the last parsed block, but it does
not reset SST, map SST memory, copy payload dwords to MMIO, start the DSP,
or send IPC. Firmware dwords now move through `user_memcpy()` into a local
`uint32` before the parser or MMIO write path can use them.

Until this dry-run path survives on the C202S, do not run `reset+all`,
`tone`, or any other firmware-copy mode that performs hardware writes.

Follow-up result: dry-run survived and parsed the full firmware image. A
single real write of selected IRAM block 10, only 4 bytes at IRAM offset
`0x0000061c`, hard locked the machine. This strongly moves the crash
boundary from parser/user-buffer handling to the SST memory map/write path.

The next source pass page-aligns the physical address before calling
`map_volatile_physical_memory()` and adds `map-only-iram` /
`map-only-dram` / `map-only-ddr` modes. The next target test should confirm
the new build tag, then try `map-only-iram 10` before any actual MMIO store.

## 2026-05-17 evidence-first implementation pass

The bring-up plan now has a concrete reference ledger:

```text
docs/terra_sound_reference_matrix.md
```

That file records source priority, confirmed Terra hardware facts, Linux /
ChromeOS constants, SST loader facts, RT5650 evidence still needed, Windows
reference rules, and driver operation safety gates.

Windows driver lookup result:

```text
CoolStar csaudiosstcatpt exposes public installer metadata and driver
artifacts, not a normal open-source driver source tree. The inspected INF
claims ACPI\INT3438, service CsAudioSSTCatPt, firmware IntcSST2.bin, and WDM
speaker/microphone interfaces. Treat this as related Chromebook SST background,
not as confirmed Terra ACPI\808622A8 evidence.
```

Safety changes staged locally:

```text
TERRA_SOUND_BUILD_TAG = 2026-05-17-evidence-gates-1
```

The firmware write path now copies the full firmware image from the devfs
caller into kernel-owned memory before parsing or copying SST blocks. Hardware
writes are also gated so non-dry-run firmware memory operations require the
SHIM reset flag in the same request. DSP start requires reset plus a full
firmware copy.

The helper now defaults to `dry-run` / `validate-firmware` when no mode is
specified. Named operations such as `copy-firmware`, `boot-firmware`,
`configure-ssp`, `route-playback`, `alloc-stream`, and `start-stream` expand to
known prerequisite chains instead of exposing raw unreset write modes by
default.

The public RT5650 I2C probe now defaults to the confirmed bus:

```text
/dev/bus/i2c/1/bus_raw
```

and accepts `--public-dump` as an explicit read-only register dump mode.

This pass has not yet been built or installed on the target. The next target
step should be a strict build, install, reboot if needed, build-tag confirmation,
then `validate-firmware` only.

## 2026-05-17 evidence-gates target build and validate-firmware result

Strict target build/install completed for the evidence-gates pass:

```text
DRIVER_BUILD_STATUS: 0
SST_HELPER_BUILD_STATUS: 0
CODEC_PROBE_BUILD_STATUS: 0
SST_HELPER_INSTALL_STATUS: 0
CODEC_PROBE_INSTALL_STATUS: 0
```

The running driver already reported the new build tag, so no reboot was needed
for this checkpoint:

```text
driver_build_tag: 2026-05-17-evidence-gates-1
```

The first post-install operation was intentionally non-writing:

```text
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  validate-firmware
```

Result:

```text
VALIDATE_STATUS: 0
firmware copy request accepted: 701694 firmware bytes, flags=0x01000000 selected_block=4294967295
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x01000000
firmware_copy_last_block: module=0 block=18 type=5 offset=0x00080000 size=256
firmware_copy_totals: iram=75152 dram=159472 ddr=465330
firmware_copy_extents: iram_end=0x0001290c dram_end=0x00026f00 ddr_end=0x00080100
```

All reset/start/IPC/stream status fields stayed at `0x8000000d` (`B_NO_INIT`),
which is the expected no-hardware-write result for `validate-firmware`.

Next rung should remain controlled: `reset-only`, then `map-only-iram 10` only
after confirming the reset status in the report.

## 2026-05-17 evidence-gates reset-only and map-only rungs

After `validate-firmware` passed, the next controlled rung was `reset-only`:

```text
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  reset-only
```

Result:

```text
RESET_ONLY_STATUS: 0
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80000000
shim_reset_status: 0x00000000
shim_reset_csr: before=0x0000790001e40001 asserted=0x0000790001e40007 released=0x0000790001e40006
firmware_copy_totals: iram=0 dram=0 ddr=0
```

The next rung was `map-only-iram 10`, deliberately selected because block 10 is
only a 4-byte IRAM block and previously hard locked when written without the
new gates:

```text
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  map-only-iram \
  10
```

Result:

```text
MAP_ONLY_IRAM10_STATUS: 0
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80800001
firmware_copy_selected_block: 10
firmware_copy_last_block: module=0 block=10 type=1 offset=0x0000061c size=4
shim_reset_status: 0x00000000
shim_reset_csr: before=0x0000790001e40006 asserted=0x0000790001e40007 released=0x0000790001e40006
firmware_copy_totals: iram=4 dram=0 ddr=0
firmware_copy_extents: iram_end=0x00000620 dram_end=0x00000000 ddr_end=0x00000000
```

Interpretation:

```text
1. The explicit reset-only operation is safe on this build.
2. Page-aligned mapping of selected IRAM block 10 after reset is safe.
3. No payload write was performed during the map-only test.
```

Next rung, if chosen, should be the actual selected 4-byte write using
`copy-iram 10`. It should not be combined with DSP start, SSP setup, routing,
or stream operations.

## 2026-05-17 evidence-gates selected IRAM write rungs

After `map-only-iram 10` passed, the first actual payload write was the
smallest IRAM block:

```text
copy-iram 10
```

Result:

```text
COPY_IRAM10_STATUS: 0
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80000001
firmware_copy_selected_block: 10
firmware_copy_last_block: module=0 block=10 type=1 offset=0x0000061c size=4
shim_reset_status: 0x00000000
firmware_copy_totals: iram=4 dram=0 ddr=0
firmware_copy_extents: iram_end=0x00000620 dram_end=0x00000000 ddr_end=0x00000000
```

The next actual write was selected IRAM block 3, the first IRAM payload at
offset zero:

```text
copy-iram 3
```

Result:

```text
COPY_IRAM3_STATUS: 0
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80000001
firmware_copy_selected_block: 3
firmware_copy_last_block: module=0 block=3 type=1 offset=0x00000000 size=352
shim_reset_status: 0x00000000
firmware_copy_totals: iram=352 dram=0 ddr=0
firmware_copy_extents: iram_end=0x00000160 dram_end=0x00000000 ddr_end=0x00000000
```

Interpretation:

```text
Selected IRAM payload writes are safe when the evidence-gates build performs
SHIM reset first and uses page-aligned physical mappings.
```

## 2026-05-17 evidence-gates selected IRAM block 15 mapping failure

The next rung attempted selected IRAM block 15:

```text
copy-iram 15
```

Result:

```text
COPY_IRAM15_STATUS: 1
firmware write failed: Invalid Argument
firmware_copy_status: 0x80000005
firmware_copy_flags: 0x80000001
firmware_copy_selected_block: 15
firmware_copy_last_block: module=0 block=15 type=1 offset=0x000006a0 size=74348
shim_reset_status: 0x00000000
firmware_copy_totals: iram=352 dram=0 ddr=0
firmware_copy_extents: iram_end=0x00000160 dram_end=0x00000000 ddr_end=0x00000000
```

This was a good failure mode: no hard lock and no KDL. The driver rejected the
operation with `B_BAD_VALUE` after reset and before any DSP start.

Interpretation:

```text
The new page-aligned mapping path aligned the physical address but did not
round the mapped length up to a full page. Haiku likely rejected the large
non-page-rounded mapping for block 15.
```

Local fix staged:

```text
TERRA_SOUND_BUILD_TAG = 2026-05-17-evidence-gates-2
```

The mapped physical length is now rounded up to a full page after adding the
intra-page offset.

## 2026-05-17 hard lock: selected IRAM block 15 after page-rounded mapping

After `copy-iram 15` initially failed safely with `B_BAD_VALUE`, the local
source was changed to round the mapped physical length up to a page boundary:

```text
TERRA_SOUND_BUILD_TAG = 2026-05-17-evidence-gates-2
```

The strict target build succeeded and the running driver reported:

```text
driver_build_tag: 2026-05-17-evidence-gates-2
```

The exact retry command was:

```text
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  copy-iram \
  15
```

Observed result:

```text
plink/telnet aborted during the command
ping 192.168.250.3: no response
```

This is a likely hard lock. The previous selected IRAM writes succeeded:

```text
copy-iram 10: 4 bytes at offset 0x0000061c
copy-iram 3:  352 bytes at offset 0x00000000
```

The crash boundary is therefore not firmware validation, reset, page-aligned
mapping, or all IRAM writes. It is probably inside the large block 15 payload
copy:

```text
block 15: type=IRAM offset=0x000006a0 size=74348
```

Next code should not retry the full block. Add a selected-block byte limit or
chunked copy mode so block 15 can be tested in small prefixes, for example:

```text
copy-iram-prefix 15 4096
copy-iram-prefix 15 8192
copy-iram-prefix 15 16384
```

The driver should record progress before each page or chunk write so a future
hard lock identifies the last completed offset inside block 15.

## 2026-05-17 KDL stack confirmation and block-progress instrumentation

The user confirmed the post-`copy-iram 15` failure was a kernel panic, with the
stack still in the Terra firmware write path:

```text
copy_firmware_block
copy_sst_firmware_image
legacy_write
common_user_io
x86_64_syscall_entry
```

This confirms the failure is owned by the audio firmware-copy path and is not a
Wi-Fi reconnect issue or unrelated EC activity.

Local instrumentation staged after this KDL:

```text
TERRA_SOUND_BUILD_TAG = 2026-05-17-block-progress-1
```

The private firmware-copy request now includes an optional `byteLimit` field.
The helper accepts it as a fifth argument after `selectedBlock`:

```text
terra_sst_firmware_copy <firmware> <device> <mode> <selected_block> <byte_limit>
```

The driver records:

```text
firmware_copy_progress: byte_limit=<request limit> target=<actual bytes> copied=<last copied byte offset>
```

Next target test after build/install should not retry the full block 15. Start
with a prefix:

```text
copy-iram 15 4096
```

Then increase the byte limit only if the previous prefix survives.

## 2026-05-17 block 15 prefix ladder

With `TERRA_SOUND_BUILD_TAG = 2026-05-17-block-progress-1`, selected IRAM block
15 was retried using byte limits. The intent was to find the crash boundary
inside the 74,348-byte payload rather than retrying the whole block.

Successful prefixes:

```text
copy-iram 15 4096
  COPY_IRAM15_4096_STATUS: 0
  firmware_copy_progress: byte_limit=4096 target=4096 copied=4096

copy-iram 15 8192
  COPY_IRAM15_8192_STATUS: 0
  firmware_copy_progress: byte_limit=8192 target=8192 copied=8192

copy-iram 15 16384
  COPY_IRAM15_16384_STATUS: 0
  firmware_copy_progress: byte_limit=16384 target=16384 copied=16384

copy-iram 15 32768
  COPY_IRAM15_32768_STATUS: 0
  firmware_copy_progress: byte_limit=32768 target=32768 copied=32768
```

Failing prefix:

```text
copy-iram 15 49152
  plink/telnet aborted during command
  ping 192.168.250.3: no response
```

Interpretation:

```text
The block 15 crash boundary is after 32 KiB and before or at 48 KiB copied.
The in-memory progress report is not enough when the machine panics, because
we cannot read it after the crash.
```

Next code should make the block 15 progress externally visible before each
chunk. Good options are:

```text
1. Add a chunk offset and chunk length to the request so we can copy only the
   32768..49152 range after reboot.
2. Add a small page/chunk delay and dprintf before each chunk so the KDL/syslog
   has a chance to show the last attempted offset.
```

The safer next implementation is request-level offset plus length. That lets us
binary-search the failing range without rewriting the already-safe prefix.

## 2026-05-17 KDL stack after 49 KiB block 15 prefix

The user confirmed the 49 KiB prefix crash was a kernel panic with this stack
shape:

```text
checked_advance
copy_firmware_bytes
read_firmware_uint32_le
copy_firmware_block
copy_sst_firmware_image
legacy_write
common_user_io
x86_64_syscall_entry
```

That keeps the failure inside the Terra firmware-copy write path. The top of
the visible stack is in the firmware-source read helper, which may be the last
inlined/source-level frame before the actual fault or may indicate corruption
triggered during the large block copy.

Local follow-up staged:

```text
TERRA_SOUND_BUILD_TAG = 2026-05-17-block-window-1
```

The private request now carries both:

```text
byteLimit   number of bytes to copy
byteOffset  offset inside the selected firmware block
```

The helper argument order is:

```text
terra_sst_firmware_copy <firmware> <device> <mode> <selected_block> <byte_limit> <byte_offset>
```

Example next test after build/install:

```text
copy-iram 15 4096 32768
```

That means: copy only 4096 bytes of block 15, beginning 32768 bytes into the
block. The driver adjusts both the firmware source and the IRAM destination, so
this tests the suspicious block range without rewriting the already-safe first
32 KiB.

The driver rejects unaligned byte offsets or limits because the copy path uses
32-bit MMIO stores.

## 2026-05-17 KDL: cumulative block 15 copy threshold

After `block-window-1` proved the individual 4 KiB windows from 32768 through
49151 were safe, the cumulative prefix from offset zero was tested again at a
smaller limit:

```text
copy-iram 15 40960 0
```

Observed result:

```text
plink/telnet aborted during command
ping 192.168.250.3: no response
```

The user confirmed another kernel panic. The visible stack again starts near:

```text
checked_advance
copy_firmware_bytes
read_firmware_uint32_le
copy_firmware_block
copy_sst_firmware_image
legacy_write
```

Current boundary:

```text
copy-iram 15 32768 0      survived
copy-iram 15 40960 0      panicked
copy-iram 15 4096 32768   survived
copy-iram 15 4096 36864   survived
copy-iram 15 4096 40960   survived
copy-iram 15 4096 45056   survived
copy-iram 15 16384 32768  survived
```

Interpretation:

```text
The failure is not a single bad firmware word or a single bad destination
address. It appears when the driver performs a cumulative copy from the start
of block 15 beyond 32 KiB in one operation.
```

Next implementation should avoid one large tight map/write loop. Copy firmware
blocks in small chunks, unmapping between chunks, and keep each chunk below the
known-safe size. A conservative first chunk size is 4096 bytes.

For full firmware loading, block 15 should be copied as a sequence of chunked
writes after the same SHIM reset instead of one 74,348-byte mapped copy.

## 2026-05-17 chunked-copy mitigation staged

After the cumulative `copy-iram 15 40960 0` panic, the local source was changed
again:

```text
TERRA_SOUND_BUILD_TAG = 2026-05-17-chunked-copy-1
TERRA_SST_COPY_CHUNK_BYTES = 4096
```

`copy_firmware_block()` no longer maps and writes the selected block range in
one long pass. It now loops over bounded chunks:

```text
1. Map at most one 4096-byte payload chunk, with page-aligned physical base and
   page-rounded mapping size.
2. Copy that chunk with explicit 32-bit MMIO stores.
3. Delete the mapping area.
4. Advance to the next chunk.
```

This keeps the public request protocol from `block-window-1`:

```text
terra_sst_firmware_copy <firmware> <device> <mode> <selected_block> <byte_limit> <byte_offset>
```

The next target test after build/install should first confirm:

```text
driver_build_tag: 2026-05-17-chunked-copy-1
```

Then retry the previously failing cumulative prefix:

```text
copy-iram 15 40960 0
```

If that survives, the next rung is:

```text
copy-iram 15 49152 0
```

## 2026-05-17 KDL: chunked copy still fails at 48 KiB cumulative prefix

`TERRA_SOUND_BUILD_TAG = 2026-05-17-chunked-copy-1` was built and loaded.
This build copies selected firmware ranges in 4096-byte map/write/unmap chunks.

Previously failing cumulative prefix retest:

```text
copy-iram 15 40960 0
```

Result:

```text
COPY_IRAM15_0_40960_CHUNKED_STATUS: 0
firmware_copy_progress: byte_offset=0 byte_limit=40960 target=40960 copied=40960
```

Next cumulative prefix:

```text
copy-iram 15 49152 0
```

Observed result:

```text
plink/telnet aborted during command
ping 192.168.250.3: no response
user confirmed kernel panic
```

Interpretation:

```text
Chunking fixed the 40 KiB cumulative prefix but did not make 48 KiB safe.
The individual high windows are still known safe, so the failure appears tied
to cumulative low-to-high block 15 copy state, not one bad source word or one
bad IRAM address.
```

Do not retry `copy-iram 15 49152 0` unchanged.

Next safer direction:

```text
Copy block 15 as independent safe windows rather than as one cumulative prefix.
For example, issue separate requests for 0..32767 and 32768..49151. If those
survive independently after reset, try a driver-side block-copy mode that
resets once but maps/writes windows in the Linux block order with a small delay
or status read between windows.
```

## 2026-05-17 chunked cumulative block 15 threshold narrowed

After `chunked-copy-1` made 40 KiB safe, the cumulative prefix limit was narrowed
further.

Successful cumulative prefixes from block 15 offset zero:

```text
copy-iram 15 40960 0
  COPY_IRAM15_0_40960_CHUNKED_STATUS: 0
  copied=40960

copy-iram 15 45056 0
  COPY_IRAM15_0_45056_CHUNKED_STATUS: 0
  copied=45056

copy-iram 15 47104 0
  COPY_IRAM15_0_47104_CHUNKED_STATUS: 0
  copied=47104

copy-iram 15 48128 0
  COPY_IRAM15_0_48128_CHUNKED_STATUS: 0
  copied=48128
```

Failing cumulative prefix:

```text
copy-iram 15 48640 0
  plink/telnet aborted during command
  ping 192.168.250.3: no response
```

Current crash boundary:

```text
safe:  48128 bytes from block 15 offset 0
panic: 48640 bytes from block 15 offset 0
```

That is a 512-byte window.

The independent high windows in this area survived, so the failure still looks
like cumulative low-to-high block 15 state rather than one bad source word or
one bad IRAM destination address.

Do not retry 48640 unchanged.

### 2026-05-17 - Different panic class reported after boundary work

After the `chunked-copy-1` boundary work, the target was not reachable by ping and the user reported a kernel panic that looked different from the earlier `checked_advance -> copy_firmware_bytes -> read_firmware_uint32_le -> copy_firmware_block -> copy_sst_firmware_image -> legacy_write` stack.

This should be treated as a separate crash class until the visible stack is captured. Do not assume it is the same `48640` prefix-copy boundary failure without evidence.

Immediate handling rule:

- Do not repeat the last known crashing probe unchanged.
- If possible, capture the top panic line and the first `terra_sound` frame from the screen.
- Resume with the safe/panic bracket only after confirming the loaded build tag and operation.

### 2026-05-17 - C++ runtime cleanup panic clue

The user reported that the latest panic appeared focused on `_ZN9__gnu_cxx9__freeresEv` or a very similar mangled `__gnu_cxx::__freeres()` symbol.

Interpretation:

- This points at C++ runtime cleanup machinery, not directly at an SST register or firmware destination address.
- The driver only used one C++ runtime feature: `new(std::nothrow)` plus `delete` for the driver device object.
- Kernel drivers should avoid pulling in libstdc++ cleanup paths where practical.

Action taken in local source:

- Build tag changed to `2026-05-17-no-cxx-new-1`.
- Removed `<new>` from `TerraSound.cpp`.
- Replaced `new(std::nothrow)` with zeroing `calloc`.
- Replaced all matching `delete device` paths with `free(device)`.

This pass intentionally does not change the SST copy algorithm. If the panic was runtime-linkage related, this should remove that crash class without changing the hardware behavior under test.

### 2026-05-17 - Photo-confirmed `__gnu_cxx` panic stack

The user provided a photo of the KDL screen for the different-looking panic.

Visible details from the photo:

- Panic class: kernel page fault while running the `terra_sst_firmware_copy` thread.
- The stack includes the normal syscall/write path after entering the driver.
- The first driver-side frames shown in `/boot/home/config/non-packaged/add-ons/kernel/drivers/dev/audio/terra_sound/0` appear to be repeated `__gnu_cxx` cleanup/free-resource frames, matching the user's earlier `_ZN9__gnu_cxx9__freeresEv` observation.

Interpretation:

- This crash is now stronger evidence for accidental C++ runtime involvement in the kernel add-on.
- It should not be counted as proof that the SST IRAM prefix boundary itself moved.
- The `2026-05-17-no-cxx-new-1` source change is the correct next stabilization step before more firmware copy probes.

Rule for next target iteration:

- Build and install `2026-05-17-no-cxx-new-1` first.
- Confirm the loaded build tag before any firmware copy test.
- If `__gnu_cxx` appears again after that build, inspect the linked symbols/build flags before continuing hardware writes.

### 2026-05-17 - `2026-05-17-no-cxx-new-1` target install and boundary probe

Target build/install:

- Uploaded `TerraSound.cpp` with build tag `2026-05-17-no-cxx-new-1`.
- Strict target build completed and installed `/boot/home/config/non-packaged/add-ons/kernel/drivers/bin/terra_sound`.
- Confirmed loaded build tag through `/dev/audio/terra_sound/0`.
- Linked dynamic section still needs only `/boot/system/develop/lib/_KERNEL_`; no `__gnu_cxx` import was visible in the build log.

Firmware copy probe:

- Operation: `copy-iram 15 48384 0`.
- Result: survived, helper exit status 0.
- Driver progress: `byte_offset=0 byte_limit=48384 target=48384 copied=48384`.
- Current known bracket for cumulative block 15 prefix copy is now 48384 bytes safe, 48640 bytes previously panicked.

### 2026-05-17 - No-C++ build narrows old block 15 prefix boundary

Under loaded build tag `2026-05-17-no-cxx-new-1`, the following cumulative block 15 prefix-copy probes all survived:

- `copy-iram 15 48512 0`, progress copied 48512.
- `copy-iram 15 48576 0`, progress copied 48576.
- `copy-iram 15 48608 0`, progress copied 48608.
- `copy-iram 15 48624 0`, progress copied 48624.
- `copy-iram 15 48632 0`, progress copied 48632.
- `copy-iram 15 48636 0`, progress copied 48636.

Interpretation:

- The old `48640` panic is increasingly likely to have been the `__gnu_cxx` runtime cleanup crash class rather than an SST IRAM hardware boundary.
- Retesting `48640` is justified only because the loaded build changed and the approach probes survived.

### 2026-05-17 - No-C++ build resolves old IRAM prefix crash, DDR copy becomes next boundary

Under loaded build tag `2026-05-17-no-cxx-new-1`:

- The old bad exact probe `copy-iram 15 48640 0` survived with status 0 and progress copied 48640.
- `copy-iram 15 49152 0` also survived, even though 49152 had previously panicked under `chunked-copy-1`.
- `copy-iram 15 57344 0` survived.
- `copy-iram 15 65536 0` survived.
- Full selected block 15 copy, `copy-iram 15 74348 0`, survived with progress copied 74348.

Conclusion:

- The previous cumulative IRAM block 15 crash was most likely the accidental C++ runtime cleanup crash class, not a real SST IRAM address boundary.
- Removing `new/delete` from the driver was a meaningful stabilization step.

Next section tests:

- `copy-dram` survived with helper status 0.
- Reported totals: `dram=159472`.
- Last copied DRAM block in report: module 0, block 17, type 2, offset 0x00007120, size 130528.

DDR test:

- Operation attempted: `copy-ddr`.
- The telnet command did not return `COPY_DDR_STATUS` or a driver report.
- Immediately afterward, ping to 192.168.250.3 failed.

Interpretation:

- Treat DDR copy as the new active hard boundary.
- Do not retry full `copy-ddr` unchanged.
- Next safe step after reboot should be DDR map-only or selected/windowed DDR copy, not full DDR copy.

### 2026-05-17 - Photo-confirmed DDR copy panic stack

The user provided a KDL photo for the `copy-ddr` failure under loaded build tag `2026-05-17-no-cxx-new-1`.

Visible stack details:

- Panic: kernel page fault while running `terra_sst_firmware_copy`.
- Driver stack returns to the firmware parser/copy path, not the previous `__gnu_cxx` cleanup class.
- Visible driver frames include:
  - `checked_advance`
  - `copy_firmware_bytes`
  - `read_firmware_uint32_le`
  - `copy_firmware_block`
  - `copy_sst_firmware_image`
  - `legacy_write`
  - `common_user_io`

Interpretation:

- This is a real DDR-copy crash class, separate from the old C++ runtime cleanup panic.
- `checked_advance()` only writes through its `next` output pointer, which is a stack local in this path, so a fault here after DDR writes strongly suggests memory corruption rather than a simple source bounds error.
- The most suspicious action is mapping and writing the ACPI DDR/IMR physical resource at `0x20000000` as if it were ordinary isolated MMIO. If Haiku's VM also owns or depends on that physical range, the next parser read/check can fault.

Next rule:

- Do not retry full `copy-ddr` unchanged.
- First run `map-only-ddr` after reboot.
- Then test selected DDR block/window copies only, starting with a very small window.

### 2026-05-17 - DDR block 1 prefix panic bracket

The user provided a KDL photo for the selected DDR block 1 prefix test.

Operation in flight:

- `copy-ddr 1 98304 0`
- Loaded build tag: `2026-05-17-no-cxx-new-1`
- Block 1 metadata from earlier reports: DDR, offset `0x00001000`, size `103794`.

Known DDR results before this panic:

- `map-only-ddr`: survived and walked all DDR blocks.
- `copy-ddr 18 256 0`: survived. This is the tiny high DDR block at offset `0x00080000`.
- `copy-ddr 1 4096 0`: survived.
- `copy-ddr 1 32768 0`: survived.
- `copy-ddr 1 65536 0`: survived.
- `copy-ddr 1 98304 0`: panicked.

Visible KDL stack for the panic:

- `checked_advance`
- `copy_firmware_bytes`
- `read_firmware_uint32_le`
- `copy_firmware_block`
- `copy_sst_firmware_image`
- `legacy_write`
- `common_user_io`
- `x86_64_syscall_entry`

Interpretation:

- The failure is now bracketed inside cumulative writes to DDR block 1, between 65536 and 98304 bytes copied from the start of the block.
- The repeated `checked_advance` top frame still looks like secondary damage. That helper is only doing arithmetic and storing through a stack-local output pointer, so a fault there after DDR writes suggests memory corruption caused by the earlier physical writes.
- The strongest working theory is that the ACPI DDR/IMR physical range at `0x20000000` is not safely isolated from Haiku's kernel-owned RAM in the way Linux expects, or Haiku has not reserved it for this device.

Immediate next rule:

- Do not retry `copy-ddr 1 98304 0` unchanged.
- Next test after reboot should narrow block 1: start with `copy-ddr 1 81920 0`, then bisect between the last safe and first panic.
- In parallel, inspect Haiku's physical memory/resource handling for the `0x20000000` range. If Haiku owns that RAM, raw writes there are unsafe and the loader needs a reserved/allocated physical buffer strategy before full firmware boot.

### 2026-05-17 - EFI memory map check for DDR/IMR region

After the DDR block 1 `98304` panic, a read-only syslog check showed:

- `0x20000000-0x20200000`: `EfiReservedMemoryType`
- `0x20200000-0x7ccd1000`: `EfiConventionalMemory`

Interpretation update:

- The simple theory that Haiku is using `0x20000000-0x20200000` as ordinary conventional RAM is not supported by the EFI map.
- The ACPI DDR/IMR range is reserved, matching Linux's expectation that it is a separate resource.
- The panic is still tied to writes into this range, but the problem is more likely a DDR/IMR write sequencing/cacheability/device-state issue, or a hazardous subrange/content pattern, rather than plain kernel RAM corruption.

### 2026-05-17 - DDR block 1 tight panic edge

The `copy-ddr 1 98240 0` probe produced a kernel panic.

Known selected DDR block 1 prefix results under `2026-05-17-no-cxx-new-1`:

- `copy-ddr 1 65536 0`: survived.
- `copy-ddr 1 81920 0`: survived.
- `copy-ddr 1 90112 0`: survived.
- `copy-ddr 1 94208 0`: survived.
- `copy-ddr 1 96256 0`: survived.
- `copy-ddr 1 97280 0`: survived.
- `copy-ddr 1 97792 0`: survived.
- `copy-ddr 1 98048 0`: survived.
- `copy-ddr 1 98176 0`: survived.
- `copy-ddr 1 98240 0`: panicked.

Block 1 metadata:

- DDR block 1 starts at firmware DDR offset `0x00001000`.
- The last safe prefix, 98176 bytes, ends at DDR offset `0x00018f80`.
- The panic prefix, 98240 bytes, would end at DDR offset `0x00018fc0`.

Interpretation:

- The current fault bracket is only 64 bytes wide in the cumulative prefix test.
- The next useful test is not another prefix. It should be an isolated window:
  `copy-ddr 1 64 98176`.
- If the isolated 64-byte window panics, the fault is tied to the DDR subrange or payload content at block-local offset 98176.
- If the isolated 64-byte window survives, the fault is tied to cumulative prior writes, ordering, cacheability, or copy pacing.

### 2026-05-17 - DDR block 1 isolated edge window survived

After the `copy-ddr 1 98240 0` prefix panic, the target rebooted and the next test wrote only the 64-byte window that separates the last safe prefix from the first known panic prefix:

- Operation: `copy-ddr 1 64 98176`
- Result: survived, helper status 0.
- Progress: `byte_offset=98176 byte_limit=64 target=64 copied=64`.

Interpretation:

- The DDR subrange from block-local offset 98176 through 98239 is not independently fatal.
- The panic requires cumulative prior writes in the same request.
- The strongest current theories are ordering/cacheability/copy-pacing effects, or a device-state issue that appears only after enough contiguous DDR writes.

Next useful options:

- Narrow the cumulative edge further with `copy-ddr 1 98208 0`.
- Or change the driver to make DDR copies more conservative: smaller DDR chunk size, delay/yield between DDR chunks, and explicit progress reporting by physical DDR address.

### 2026-05-17 - DDR block 1 prefix edge narrowed again

The `copy-ddr 1 98208 0` cumulative prefix probe produced another kernel panic.

Updated selected DDR block 1 prefix bracket:

- `copy-ddr 1 98176 0`: survived.
- `copy-ddr 1 98208 0`: panicked.

The isolated window test still matters:

- `copy-ddr 1 64 98176`: survived.

Interpretation:

- The edge is now only 32 bytes wide in the cumulative prefix test.
- Since the isolated 64-byte window survived, the bytes themselves are not independently fatal.
- Continuing to bisect with the same copy routine is less useful than changing the DDR copy behavior.

Next implementation direction:

- Keep IRAM/DRAM behavior unchanged.
- Add a DDR-specific paced copy path using much smaller chunks and a short `snooze()` between DDR chunks.
- Add more explicit progress reporting so a future panic identifies the physical DDR address and block-local progress.

### 2026-05-17 - DDR paced copy did not move the block 1 edge

Build `2026-05-17-ddr-paced-1` changed only the DDR copy path:

- DDR chunk size reduced from 4096 bytes to 32 bytes.
- Added a 1 ms `snooze()` between DDR chunks.
- Added `firmware_copy_physical` to the report.

Result:

- Retest operation: `copy-ddr 1 98208 0`.
- Outcome: kernel panic again before the helper returned a status line.

Interpretation:

- The failure did not move after drastically reducing DDR chunk size and adding pacing.
- This weakens the timing/pacing theory.
- The likely problem is not simply that writes are too fast or mappings are too large.
- Current working theory: the Haiku DDR mapping/write method is wrong for this reserved resource, or a required LPE/IMR setup step is missing before large DDR writes.

Rule:

- Do not keep bisecting `copy-ddr 1` with the same physical write method.
- Next step should inspect Haiku physical-memory mapping cache attributes and Linux SST DDR mapping/setup behavior before any more risky DDR writes.

### 2026-05-17 - Pivot to uncached physical mappings

The DDR paced-copy build `2026-05-17-ddr-paced-1` still panicked on `copy-ddr 1 98208 0`.

Interpretation update:

- Reducing DDR chunks to 32 bytes and adding a 1 ms pause did not move the edge.
- This makes plain pacing or mapping size unlikely as the primary cause.
- Haiku examples for device-like physical regions use `B_UNCACHED_MEMORY` in the `map_physical_memory()` address spec.
- Our `map_volatile_physical_memory()` helper had been using only `B_ANY_KERNEL_BLOCK_ADDRESS`, which may leave the mapping cacheable depending on platform behavior.

Action taken in local source:

- Build tag changed to `2026-05-17-uncached-maps-1`.
- Both `map_volatile_physical_memory()` overloads now pass:
  `B_ANY_KERNEL_BLOCK_ADDRESS | B_UNCACHED_MEMORY`
- DDR pacing and `firmware_copy_physical` reporting from `ddr-paced-1` are retained.

Next test after build/install/reboot:

- Confirm loaded tag `2026-05-17-uncached-maps-1`.
- Retest only the known edge: `copy-ddr 1 98208 0`.
- If it survives, continue with `copy-ddr 1 98240 0` and then larger prefixes.

### 2026-05-17 - Uncached physical mapping did not move DDR edge

Build `2026-05-17-uncached-maps-1` retained DDR pacing and changed both physical mapping helpers to use:

`B_ANY_KERNEL_BLOCK_ADDRESS | B_UNCACHED_MEMORY`

Loaded tag was confirmed before testing.

Retest:

- Operation: `copy-ddr 1 98208 0`
- Result: kernel panic again before helper status returned.

Interpretation:

- The cumulative DDR block 1 edge did not move after adding uncached mappings.
- The edge also did not move after reducing DDR chunks to 32 bytes and adding 1 ms sleeps.
- Therefore the issue is unlikely to be simple cacheability, copy pace, or map-window size.
- The current physical DDR write strategy is not safe enough to continue escalating.

Rule:

- Stop rerunning `copy-ddr 1 98208 0` variants.
- Next work should change strategy, not parameters: inspect Linux SST DDR setup in detail, and avoid raw writes into the ACPI DDR/IMR resource unless the required IMR/power/protection state is proven.

### 2026-05-17 - Direct source reads inside hardware copy loop

Build `2026-05-17-uncached-maps-1` still panicked on `copy-ddr 1 98208 0`.

Additional source review against Linux showed another structural difference:

- Linux validates/parses firmware into a memcpy list, then streams each block with `memcpy32_toio()` / `__iowrite32_copy()`.
- Our inner hardware-copy loop still called `read_firmware_uint32_le()` for every word.
- That helper calls `copy_firmware_bytes()`, which calls `checked_advance()`.
- Every DDR panic stack has shown `checked_advance -> copy_firmware_bytes -> read_firmware_uint32_le -> copy_firmware_block`.

Action taken in local source:

- Build tag changed to `2026-05-17-direct-source-copy-1`.
- `copy_firmware_block()` still validates the whole selected block/window before any write.
- Inside the hardware-copy loop, it now reads four bytes directly from the validated kernel-owned firmware buffer and assembles the little-endian word locally.
- This removes the per-word parser/bounds-check helper calls from the hardware-copy hot path.

Expected diagnostic value:

- If the same DDR edge survives, the repeated helper call pattern was part of the fault exposure.
- If it still panics, the stack should move away from `checked_advance`, giving a more honest crash site.

### 2026-05-17 - Haiku audio driver comparison before further Terra writes

After repeated DDR-edge panics, we paused target testing and compared Terra against
Haiku-supported audio drivers that already solve similar classes of problems.

Reference drivers inspected:

- `hda`: modern PCI audio controller with MMIO registers, command rings,
  DMA stream buffers, and buffer descriptor lists.
- `echo`: DSP-based audio hardware with firmware loading, DSP handshakes,
  and a DSP-visible communication page.
- `ac97/geode`: simpler DMA audio path using contiguous buffers and
  descriptor memory.
- `generic/util.c` and `ice1712`: shared examples of Haiku-owned contiguous
  allocation and physical-address discovery.

Important Haiku patterns:

- Working Haiku audio drivers allocate DMA/shared memory through Haiku first.
  Common pattern:
  `create_area()` or `vm_create_anonymous_area()` with contiguous constraints,
  then `get_memory_map()` to obtain the physical address programmed into the
  device.
- `generic/util.c` forces 32-bit contiguous memory because much of the older
  audio code cannot safely handle physical addresses above 4 GB.
- `hda` allocates CORB/RIRB/position buffers, stream buffers, and BDL memory as
  Haiku-owned contiguous areas. If DMA snooping is unavailable, it explicitly
  changes the area memory type with `vm_set_area_memory_type(...,
  B_UNCACHED_MEMORY)`.
- `hda` maps PCI MMIO registers with `map_physical_memory()`, but DMA payload
  memory is still owned by Haiku areas.
- `ac97/geode` follows the same model for stream buffers and descriptor lists:
  allocate contiguous memory, get a physical address, then program descriptor
  state.
- `echo` is the closest firmware/DSP reference. It allocates DSP-visible
  memory with `echo_mem_alloc()`, which goes through the common audio
  `alloc_mem()` path. The DSP communication page is zeroed, its physical
  address is recorded, and the address is later sent to the DSP.
- `echo` firmware loading is gated by hardware status. `Write_DSP()` waits for
  the host-write-empty bit before writing each word. `LoadDSP()` sends reset,
  waits for HF3, writes firmware block metadata and words, sends a final zero,
  waits for HF4, then sends `DSP_FNC_SET_COMMPAGE_ADDR` and the communication
  page physical address.

Contrast with current Terra SST path:

- Terra currently maps the ACPI DDR/IMR physical resource and writes firmware
  bytes into it directly.
- The known failure is cumulative DDR block 1 copying. Small isolated windows
  survive, but the cumulative prefix panics at roughly the same point even after
  pacing, uncached mappings, and removing per-word parser helper calls from the
  hardware-copy loop.
- Haiku's supported audio drivers do not provide a reassuring precedent for
  repeatedly mapping and raw-writing a reserved physical DDR/IMR resource from a
  user-triggered diagnostic path.

New working theory:

- The issue is more likely a resource-ownership, firmware-load protocol, or
  required SST/IMR state problem than a simple C++ runtime, parser, pacing,
  cacheability, or bad source-byte problem.
- The Linux SST path may rely on platform setup assumptions that are not yet
  true in our Haiku driver.
- Terra should move closer to the Haiku-supported pattern: stable owned memory
  objects, persistent mappings where appropriate, full prevalidated firmware
  plans, and hardware writes only after explicit reset/status prerequisites.

Rules before further risky target writes:

- Do not rerun the same `copy-ddr 1 98208 0` experiment with only parameter
  tweaks.
- Add a Terra firmware copy-plan stage that parses all blocks before any
  hardware writes and reports exact target ranges.
- Recheck Linux SST DDR/IMR setup before deciding whether Terra should:
  keep using the ACPI DDR/IMR reserved physical range, but map and manage it as
  one persistent driver-owned resource after reset; or allocate Haiku-owned
  contiguous memory and point SST at that physical address if the hardware and
  firmware format allow that.
- Keep ordinary device reads read-only. Firmware copy and SST memory writes must
  remain explicit named operations with build tags and last-operation progress
  reporting.

### 2026-05-17 - Copy-plan preflight added

Build tag prepared:

- `2026-05-17-copy-plan-1`

Source change:

- Added a dedicated SST firmware copy-plan pass.
- The plan pass validates the complete firmware image before any reset or SST
  memory write.
- The plan pass checks:
  - expected firmware size
  - firmware signature
  - firmware header file size
  - every module extent
  - every block header extent
  - every block payload extent
  - every known IRAM/DRAM/DDR target memory range
  - selected copy-window byte offset and byte limit alignment
- The devfs report now includes:
  - `firmware_plan_status`
  - planned module count
  - planned block count
  - selected block count
  - copy-candidate block count
  - full-image IRAM/DRAM/DDR totals
  - full-image IRAM/DRAM/DDR end offsets

Safety effect:

- Firmware format or target-range problems now fail before `reset_sst_dsp_for_firmware_copy()`.
- Hardware-copy traversal still exists, but it is no longer the first place the
  driver discovers malformed later blocks or out-of-range target windows.
- This moves Terra closer to Haiku's existing audio-driver pattern: build and
  validate owned driver state first, then perform hardware operations only from
  an already-validated plan.

Next safe test:

- Strict build only.
- If the build passes, install and run a read-only report plus
  `validate-firmware` / dry-run style request first.
- Do not run DDR copy again until the report confirms the copy plan is being
  produced correctly on target.

### 2026-05-17 - Copy-plan build and dry-run target result

Target build/install:

- Source uploaded to `/boot/home/terra_sound_build/TerraSound.cpp`.
- Strict target build reached the linked-object inspection stage.
- Linked driver still depends only on `/boot/system/develop/lib/_KERNEL_`.
- Driver loaded after reboot with build tag `2026-05-17-copy-plan-1`.

Read-only report after reboot:

- `driver_build_tag: 2026-05-17-copy-plan-1`
- Initial `firmware_plan_status` was still `B_NO_INIT`, as expected before a
  firmware request.

Dry-run request:

- Helper command mode: `validate-firmware`
- Flags: `0x01000000`
- Firmware bytes: `701694`
- Result: request accepted.

Driver report after dry-run:

- `firmware_copy_status: 0x00000000`
- `firmware_plan_status: 0x00000000`
- `firmware_plan: modules=1 blocks=19 selected=19 copy=0`
- `firmware_plan_totals: iram=75152 dram=159472 ddr=465330`
- `firmware_plan_extents: iram_end=0x0001290c dram_end=0x00026f00 ddr_end=0x00080100`

Interpretation:

- The complete firmware image parses and validates on target without hardware
  reset or memory writes.
- The copy-plan reporting path works.
- The full DDR firmware extent ends at `0x80100`, safely inside the 2 MiB DDR
  resource window.
- This confirms the old crash is not explained by malformed firmware metadata
  or a simple target-range overflow.

Next rung:

- `reset-only`, followed by a read-only report.
- Then `map-only-ddr`, but still no DDR writes.

### 2026-05-17 - Reset-only and map-only-ddr target results

`reset-only` result:

- Helper flags: `0x80000000`
- Request accepted.
- `firmware_plan_status: 0x00000000`
- `firmware_plan: modules=1 blocks=19 selected=19 copy=0`
- `shim_reset_status: 0x00000000`
- CSR before reset: `0x0000790001e40001`
- CSR asserted: `0x0000790001e40007`
- CSR released: `0x0000790001e40006`

`map-only-ddr` result:

- Helper flags: `0x80800004`
- Request accepted.
- `firmware_plan_status: 0x00000000`
- `firmware_plan: modules=1 blocks=19 selected=19 copy=3`
- Last mapped block: module 0, block 18, type 5, DDR offset `0x00080000`,
  size 256.
- Progress reached 256 bytes in that last block.

Interpretation:

- The new copy-plan gate is compatible with reset-only and map-only-ddr.
- Reset remains stable.
- Mapping the DDR firmware ranges remains stable.
- We still have not made another DDR write after the earlier panic series.

Linux SST comparison checked while testing:

- Linux maps the ACPI DDR resource from `platform_get_resource(...,
  acpi_ddr_index)` and `devm_ioremap()`.
- Linux caches the firmware in kernel memory and parses it into a memcpy list
  before loading.
- Linux `sst_load_fw()` requires `SST_RESET`, updates CPU latency QoS to avoid
  deeper C-states during firmware load, resets the DSP, performs the memcpy
  list, writes the DCCM DDR base and feature word, starts the DSP, and waits
  for firmware-download acknowledgement.
- Linux uses `__iowrite32_copy()` through `memcpy32_toio()` for IRAM, DRAM,
  mailbox, and DDR copies.

Sources:

- Linux SST loader: https://codebrowser.dev/linux/linux/sound/soc/intel/atom/sst/sst_loader.c.html
- Linux SST ACPI mapping: https://codebrowser.dev/linux/linux/sound/soc/intel/atom/sst/sst_acpi.c.html
- Linux SST suspend/resume memory copy reference: https://codebrowser.dev/linux/linux/sound/soc/intel/atom/sst/sst.c.html

Next implementation direction:

- Move the Terra copy path closer to Linux:
  - use the copy-plan as the authoritative firmware load plan
  - keep SST state explicit
  - map hardware regions once per operation instead of repeatedly mapping each
    tiny chunk
  - add a CPU-idle / latency note or Haiku equivalent if available
  - do not retry DDR writes until the copy path has changed shape

### 2026-05-17 - Block-stable mapping change prepared

Build tag prepared:

- `2026-05-17-block-map-1`

Source change:

- `copy_firmware_block()` now maps the selected target block once.
- The copy loop still proceeds in bounded chunks and still reports byte and
  physical progress.
- The map-only path now walks the planned chunks through the same block mapping
  without writing.
- This removes the previous map/delete cycle from every 32-byte DDR chunk.

Reason:

- Haiku's supported audio drivers keep DMA/MMIO memory mappings stable while
  operating on them.
- Linux maps the SST DDR resource once during device setup, then uses
  `memcpy32_toio()` against that mapped resource.
- The old Terra DDR path was structurally unlike both references.

Next safe test:

- Strict build.
- Reboot to load the new tag.
- Confirm read-only report.
- Run `validate-firmware`.
- Run `map-only-ddr`.
- Only if those pass should we consider a tiny selected DDR write again.

### 2026-05-17 - Block-map build and no-write target result

Target build/install:

- Source uploaded to `/boot/home/terra_sound_build/TerraSound.cpp`.
- Strict target build reached linked-object inspection again.
- Linked driver still depends only on `/boot/system/develop/lib/_KERNEL_`.

Reboot:

- Correct Haiku reboot command confirmed as `shutdown -r -q -d 0`.
- Loaded build tag after reboot: `2026-05-17-block-map-1`.

Safe checks:

- `validate-firmware` accepted.
- `map-only-ddr` accepted.

Report after `map-only-ddr`:

- `firmware_copy_status: 0x00000000`
- `firmware_plan_status: 0x00000000`
- `firmware_plan: modules=1 blocks=19 selected=19 copy=3`
- Last mapped block: module 0, block 18, type 5, offset `0x00080000`,
  size 256.

Interpretation:

- The new one-mapping-per-block path is at least safe for dry-run and DDR
  map-only operation.
- No DDR write has been retried yet on this build.

Next rung:

- Tiny known-safe DDR write: `copy-ddr 18 256 0`.
- If that survives, retry small selected windows on DDR block 1 from below the
  old danger zone.

### 2026-05-17 - First DDR write on block-map build

Tiny DDR write:

- Command mode: `copy-ddr`
- Selected block: 18
- Byte limit: 256
- Byte offset: 0
- Flags: `0x80000004`
- Result: accepted, no panic.

Report:

- `firmware_copy_status: 0x00000000`
- `firmware_plan_status: 0x00000000`
- `firmware_plan: modules=1 blocks=19 selected=1 copy=1`
- Last block: module 0, block 18, type 5, offset `0x00080000`,
  size 256.
- Progress: target 256, copied 256.
- Final physical progress: `0x0000000020080100`

Interpretation:

- The new block-stable mapping path can perform at least a small DDR write.
- Continue with DDR block 1 from small prefixes upward.

### 2026-05-17 - DDR block 1 old edge cleared, full DDR still unsafe

DDR block 1 ladder on `2026-05-17-block-map-1`:

- `copy-ddr 1 4096 0`: survived.
- `copy-ddr 1 65536 0`: survived.
- `copy-ddr 1 90112 0`: survived.
- `copy-ddr 1 98176 0`: survived.
- `copy-ddr 1 98208 0`: survived.
- `copy-ddr 1 98304 0`: survived.
- `copy-ddr 1 103792 0`: survived.

Important result:

- The old first-known-panic point was `copy-ddr 1 98208 0`.
- That exact point now survives with block-stable mapping.
- Therefore the old crash edge was probably caused by the repeated chunk
  map/delete copy shape, not by the DDR bytes at physical `0x20018fa0`.

Full DDR-only attempt:

- Command mode: `copy-ddr`
- Flags: `0x80000004`
- Selected block: all
- Expected DDR copy-candidate blocks from plan: 3
- Result: telnet connection aborted before the helper printed acceptance.
- Follow-up ping to `192.168.250.3` failed.

Interpretation:

- Full DDR-only copy is still unsafe.
- DDR block 1 is no longer the likely culprit.
- Next target-side isolation should test the other DDR copy-candidate block
  before block 18, then full DDR again only after that block is understood.

Hard stop:

- Target is unreachable after the full DDR-only attempt.
- Wait for manual reboot before any more target commands.

### 2026-05-17 - Local DDR block table after full-DDR failure

Parsed local `third_party/linux_firmware/intel/fw_sst_22a8.bin` block table.

DDR blocks:

- Block 1: size 103,794, DDR offset `0x00001000`, end `0x0001a572`.
- Block 2: size 361,280, DDR offset `0x0001a580`, end `0x000728c0`.
- Block 18: size 256, DDR offset `0x00080000`, end `0x00080100`.

Interpretation:

- Block 1 is now very likely safe, because the 103,792-byte aligned prefix
  survived.
- Block 18 is safe, because the complete 256-byte block survived.
- Block 2 is now the main suspect for the full-DDR failure.

Local source cleanup prepared while target is down:

- Build tag prepared: `2026-05-17-copy-window-report-1`.
- Added a `get_firmware_copy_window()` helper.
- `firmware_copy_totals` and `firmware_copy_extents` now report the selected
  byte window for non-dry-run copies instead of always reporting the whole
  firmware block size.

Next target ladder after manual reboot:

- Build/install `2026-05-17-copy-window-report-1`.
- Confirm tag, validate firmware, map-only DDR.
- Test DDR block 2 in small prefixes: 4096, 65536, 131072, then continue
  upward if stable.

### 2026-05-17 - Panic screen from full DDR-only attempt

User provided the KDL screen before reboot.

Visible panic details:

- Panic type: `vm_page_fault`, unhandled page fault in kernel space.
- Fault address appears to be near null, shown as `0x10`.
- Faulting thread: `terra_sst_firmware_copy`.
- Relevant stack:
  - `copy_firmware_block(...)`
  - `copy_sst_firmware_image(...)`
  - `legacy_write(...)`
  - `common_user_io(...)`
  - syscall entry

Important interpretation:

- The old parser-helper stack is gone. The panic is no longer centered on
  `checked_advance`, `copy_firmware_bytes`, or `read_firmware_uint32_le`.
- The crash now lands in the actual hardware copy path.
- Because selected DDR block 1 and block 18 writes survived, the full-DDR crash
  is most likely in DDR block 2 or in the transition to that block.
- The near-null fault address means we should also guard against an impossible
  or bad mapped virtual address from the physical-memory mapping path, even if
  the area call itself reports success.

Local source guard prepared:

- Build tag prepared: `2026-05-17-ddr-selected-only-1`.
- Added a null mapped-address check after `map_volatile_physical_memory()`.
- Disabled full unselected DDR writes for now. Any non-dry-run, non-map-only
  request with DDR selected and `selectedBlock == 0xffffffff` now returns
  `B_NOT_ALLOWED`.
- Selected DDR block writes are still allowed so block 2 can be isolated.

Additional page-fault prevention added before returning to target:

- Confirmed from Haiku source that ordinary drivers should not rely on a
  debugger-style page-fault recovery wrapper for MMIO. Page-fault handling here
  must be prevention, not recovery.
- Added explicit write-window validation. Hardware writes are now refused unless
  the selected copy window is 32-bit aligned in size.
- Added mapped-area validation:
  - mapping pointer must be non-null
  - mapped size must be non-zero
  - page offset must fit inside the mapped area
  - mapped virtual address must not be in the low/null page
  - at least one 32-bit word must fit after the page offset
- Added per-word write-offset validation before every MMIO store:
  - computed write offset must fit inside the mapped area
  - the 32-bit word must fit fully inside the mapped area
  - the write offset must be 32-bit aligned
- Added report fields:
  - `firmware_map_status`
  - mapped physical address
  - mapped virtual address
  - mapped size
  - page offset
  - last write virtual address

Next target ladder after reboot:

- Build/install `2026-05-17-ddr-selected-only-1`.
- Confirm tag.
- Confirm `validate-firmware`.
- Confirm `map-only-ddr`.
- Confirm full `copy-ddr` now fails safely with an error instead of KDL.
- Test selected DDR block 2 prefixes.

### 2026-05-17 - Page-fault guard build loaded

Target build/install:

- `2026-05-17-ddr-selected-only-1` built with strict warnings-as-errors.
- First build attempt caught a useless cast in the new mapping report code.
- Cast was removed and the second strict build passed.
- Linked driver still depends only on `/boot/system/develop/lib/_KERNEL_`.

Loaded report after reboot:

- `driver_build_tag: 2026-05-17-ddr-selected-only-1`
- New map report fields are present:
  - `firmware_map_status`
  - `firmware_map`

Safe ladder:

- `validate-firmware`: accepted.
- `map-only-ddr`: accepted.
- Plain full `copy-ddr`: failed safely with `Operation not allowed`.
- Driver report after rejected full DDR copy:
  - `firmware_copy_status: 0x8000000f`
  - Previous map-only DDR plan remained visible.
  - Last map-only block: block 18 at physical `0x20080000`,
    mapped virtual `0xffffffff82117000`, size 4096.

Interpretation:

- Full DDR writes are now fenced off before hardware copy.
- The map-only path still works with the extra page-fault prevention checks.
- Continue with selected block 2 prefixes.

### 2026-05-17 - Selected DDR block 2 first boundary

Selected DDR block 2 metadata:

- Type: DDR
- DDR offset: `0x0001a580`
- Size: `361280`
- Physical start: `0x2001a580`
- Physical end: `0x200728c0`

Block 2 prefix tests on `2026-05-17-ddr-selected-only-1`:

- `copy-ddr 2 4096 0`: survived.
- `copy-ddr 2 65536 0`: telnet connection aborted before helper returned.
- Follow-up ping to `192.168.250.3` failed.

Report from the surviving 4096-byte prefix:

- `firmware_copy_status: 0x00000000`
- `firmware_copy_last_block: module=0 block=2 type=5 offset=0x0001a580 size=361280`
- Progress: target 4096, copied 4096.
- Final physical progress: `0x000000002001b580`
- Map status: `0x00000000`
- Mapped physical base: `0x000000002001a000`
- Mapped virtual base: `0xffffffff8209c000`
- Mapped size: 8192
- Page offset: 1408
- Last write virtual: `0xffffffff8209d57c`

Interpretation:

- The page-fault prevention telemetry looks sane for the 4096-byte successful
  copy.
- The next hard failure is inside block 2, between 4096 and 65536 copied bytes.
- Block 1 and block 18 remain likely-safe.

Hard stop:

- Target is unreachable after `copy-ddr 2 65536 0`.
- Wait for manual reboot before continuing.

Next ladder after reboot:

- Do not jump directly back to 65536.
- Test block 2 prefixes: 8192, 16384, 32768, 49152, then narrow from there.
- Ask for a panic screen if available, because the new report fields should
  help correlate a faulting address with the mapped block range.

### 2026-05-17 - Panic screen from block 2 65536 attempt

User provided the KDL screen for `copy-ddr 2 65536 0`.

Visible panic details:

- Panic type: `vm_page_fault`, unhandled page fault in kernel space.
- Fault address appears near null again.
- Thread: `terra_sst_firmware_copy`.
- Relevant stack:
  - `validate_firmware_write_offset(...)`
  - `copy_firmware_block(...)`
  - `copy_sst_firmware_image(...)`
  - `legacy_write(...)`
  - `common_user_io(...)`

Interpretation:

- Even safety helpers in the hot copy loop must be simple enough that they
  cannot become the crash site.
- Haiku has debugger and user-memory fault-handler paths, but those are not an
  appropriate recovery mechanism for ordinary MMIO driver writes.
- For this driver, page-fault handling must be done by preventing unsafe write
  windows from being attempted at all.

Local source hardening prepared:

- Build tag prepared: `2026-05-17-ddr-window-cap-1`.
- Removed the per-word out-parameter validator from the hot path.
- The copy loop now computes and validates mapped write offsets inline with
  value-only arithmetic before any MMIO store.
- Added `TERRA_SST_DDR_SAFE_WRITE_WINDOW_BYTES` with a temporary value of
  4096.
- Any DDR hardware-write window larger than 4096 bytes now returns
  `B_NOT_ALLOWED`.

Consequences:

- `copy-ddr 2 65536 0` should now fail safely before touching DDR.
- Block 2 can still be tested page-by-page using:
  - `copy-ddr 2 4096 0`
  - `copy-ddr 2 4096 4096`
  - `copy-ddr 2 4096 8192`
  - and so on.
- This is slower, but it keeps the kernel alive while we locate bad subranges.

### 2026-05-17 - DDR window cap loaded and first page windows

Build/install:

- `2026-05-17-ddr-window-cap-1` built with strict warnings-as-errors.
- Linked driver still imports only `/boot/system/develop/lib/_KERNEL_`.
- Loaded tag after reboot: `2026-05-17-ddr-window-cap-1`.

Safety check:

- Former crash command `copy-ddr 2 65536 0` now fails safely with
  `Operation not allowed`.
- Ping remained alive afterward.

Block 2 4 KiB windows:

- `copy-ddr 2 4096 0`: previously survived on `ddr-selected-only-1`.
- `copy-ddr 2 4096 4096`: survived on `ddr-window-cap-1`.

Report for `copy-ddr 2 4096 4096`:

- `firmware_copy_status: 0x00000000`
- `firmware_copy_progress: byte_offset=4096 byte_limit=4096 target=4096 copied=4096`
- Final physical progress: `0x000000002001c580`
- Mapped physical base: `0x000000002001b000`
- Mapped virtual base: `0xffffffff8209c000`
- Mapped size: 8192
- Page offset: 1408
- Last write virtual: `0xffffffff8209d57c`
- `firmware_copy_totals: ... ddr=4096`
- `firmware_copy_extents: ... ddr_end=0x0001c580`

Next page-window ladder:

- `copy-ddr 2 4096 8192`
- `copy-ddr 2 4096 12288`
- Continue one page window at a time until a specific bad offset is found.

### 2026-05-17 - DDR block 2 bad 4 KiB window found

Block 2 page-window tests on `2026-05-17-ddr-window-cap-1`:

- `copy-ddr 2 4096 8192`: survived.
- `copy-ddr 2 4096 12288`: survived.
- `copy-ddr 2 4096 16384`: survived.
- `copy-ddr 2 4096 20480`: survived.
- `copy-ddr 2 4096 24576`: survived.
- `copy-ddr 2 4096 28672`: survived.
- `copy-ddr 2 4096 32768`: survived.
- `copy-ddr 2 4096 36864`: survived.
- `copy-ddr 2 4096 40960`: telnet connection aborted before helper returned.
- Follow-up ping to `192.168.250.3` failed.

Computed failing range:

- Block 2 DDR offset: `0x0001a580`.
- Failing block-local byte offset: `0x0000a000`.
- Failing DDR offset: `0x00024580`.
- Failing physical start: `0x20024580`.
- 4 KiB test window end: `0x20025580`.

Interpretation:

- The dangerous region is now localized. It is not the entire DDR block 2.
- The driver still needs a known-bad-window denylist so repeated tests return
  `B_NOT_ALLOWED` instead of KDL.

Next source hardening:

- Add a temporary denylist for the observed faulting DDR range.
- Continue with smaller sub-window probes around `0x20024580` only after the
  denylist is installed, and only when the requested window does not intersect
  the denied range.

### 2026-05-17 - DDR fault-window denylist prepared

Build tag prepared:

- `2026-05-17-ddr-fault-window-1`

Source change:

- Added a temporary denylist for the observed faulting DDR window:
  - start DDR offset: `0x00024580`
  - size: `0x00001000`
- Any DDR hardware-write window that intersects that range now returns
  `B_NOT_ALLOWED`.
- Map-only operations are not denied by this guard because they do not perform
  MMIO stores.

Purpose:

- Prevent repeated KDLs on the known bad window.
- Allow continued selected-window probing outside the denied range.

Next target checks after reboot:

- Build/install `2026-05-17-ddr-fault-window-1`.
- Confirm tag.
- Confirm `copy-ddr 2 4096 40960` now fails safely.
- Continue at the next non-overlapping offset, `45056`.

### 2026-05-17 - DDR fault-window build installed, reboot pending recovery

Target work:

- Uploaded `TerraSound.cpp` for `2026-05-17-ddr-fault-window-1`.
- Strict target build/install completed.
- Linked driver still imports only kernel symbols from `_KERNEL_`.
- Reboot requested with `shutdown -r -q -d 0`.

Current target status:

- The host did not respond to ping after the first post-reboot wait.
- A second wait window also timed out.
- No post-reboot tag confirmation has been performed yet.

Next step when the host is reachable:

- Confirm loaded tag is `2026-05-17-ddr-fault-window-1`.
- Confirm known bad window `copy-ddr 2 4096 40960` returns
  `Operation not allowed`.
- Continue with `copy-ddr 2 4096 45056`.

### 2026-05-17 - Second adjacent DDR fault window

After the target came back:

- Confirmed loaded tag: `2026-05-17-ddr-fault-window-1`.
- Confirmed `copy-ddr 2 4096 40960` failed safely with
  `Operation not allowed`.
- Tried next window: `copy-ddr 2 4096 45056`.
- Telnet connection aborted before the helper returned.
- Follow-up ping failed.

Computed second failing range:

- Block-local byte offset: `0x0000b000`.
- DDR offset: `0x00025580`.
- Physical start: `0x20025580`.
- 4 KiB test window end: `0x20026580`.

Interpretation:

- The denied/faulting area is at least two adjacent 4 KiB test windows.
- Treat the known bad DDR range as one contiguous 8 KiB region:
  `0x00024580` through `0x00026580`.

Local source update prepared:

- Build tag prepared: `2026-05-17-ddr-fault-window-2`.
- Expanded `TERRA_SST_DDR_FAULT_WINDOW_SIZE` from `0x1000` to `0x2000`.

Next target step after manual reboot:

- Build/install `2026-05-17-ddr-fault-window-2`.
- Confirm both denied windows fail safely:
  - `copy-ddr 2 4096 40960`
  - `copy-ddr 2 4096 45056`
- Continue at the next non-overlapping offset: `49152`.

### 2026-05-17 - Parser-helper page fault screen

User provided the KDL screen for the second adjacent DDR fault attempt.

Visible stack:

- `checked_advance(...)`
- `copy_firmware_bytes(...)`
- `read_firmware_uint32_le(...)`
- `copy_sst_firmware_image(...)`
- `legacy_write(...)`
- `common_user_io(...)`

Interpretation:

- This panic is not in the MMIO write store.
- The stack is back inside the firmware parser helper chain.
- The safest response is the same pattern we used for the MMIO loop: remove the
  out-parameter helper chain from the request hot path.

Local source update prepared:

- Build tag prepared: `2026-05-17-parser-inline-1`.
- Removed `checked_advance()` from the firmware request path.
- Removed `copy_firmware_bytes()` from the firmware request path.
- `read_firmware_uint32_le()` now performs direct local bounds checks and
  assembles the little-endian word directly from the kernel-owned firmware
  buffer.
- Firmware module and block extent checks are now inline value arithmetic in
  both the copy-plan pass and the copy pass.
- `copy_firmware_block()` now validates the source firmware range with direct
  arithmetic before mapping any hardware memory.

Expected result:

- The exact parser-helper KDL stack should no longer be reachable in the next
  build.
- Known DDR fault windows remain denied by the `0x00024580` plus `0x2000`
  denylist.

### 2026-05-17 - Parser telemetry follow-up

After loading `2026-05-17-parser-inline-1`, the two known DDR fault windows
were rejected safely:

- `copy-ddr 2 4096 40960`
- `copy-ddr 2 4096 45056`

The next window, `copy-ddr 2 4096 49152`, also returned
`Invalid Argument`. That was unexpected because block 2 is much larger than
that offset, and the known bad DDR window should end at `0x00026580`.

User then provided another KDL screen that still showed the old parser-helper
shape:

- `checked_advance(...)`
- `copy_firmware_bytes(...)`
- `read_firmware_uint32_le(...)`
- `copy_sst_firmware_image(...)`
- `legacy_write(...)`

Local source update prepared:

- Build tag prepared: `2026-05-17-parser-telemetry-1`.
- Added `firmware_plan_debug` report fields.
- The copy-plan pass now records parser stage, cursor, module index, block
  index, file-size field, module count, module size, module block count, block
  type, block size, and block target offset before returning an error.

Next target step:

- Build/install `2026-05-17-parser-telemetry-1`.
- Confirm build tag.
- Run `validate-firmware` first.
- If that passes, rerun only the safe-return DDR window checks before testing
  any new DDR slice.

### 2026-05-17 - Firmware header-size bug found

Target result with `2026-05-17-parser-telemetry-1`:

- Build tag confirmed.
- `validate-firmware` returned `Invalid Argument`.
- Reported telemetry:
  - `firmware_plan_debug: stage=6`
  - `file_size=701662`
  - `module_count=1`

Interpretation:

- Stage 6 is the file-size match check.
- The firmware file has 701694 bytes.
- The file-size field is 701662.
- The difference is 32 bytes, which is the real SST firmware header size.
- Our `terra_sst_fw_header` struct was missing the four-byte `$SST`
  signature field, so `sizeof(terra_sst_fw_header)` was 28 instead of 32.

Local source update prepared:

- Build tag prepared: `2026-05-17-fw-header-size-1`.
- Added `char signature[4]` to `terra_sst_fw_header`.

Next target step:

- Build/install `2026-05-17-fw-header-size-1`.
- Confirm `validate-firmware` now reaches `stage=0xffffffff` and
  `firmware_plan_status: 0x00000000`.

### 2026-05-17 - Firmware parser milestone

Target result with `2026-05-17-fw-header-size-1`:

- Build tag confirmed.
- `validate-firmware` accepted the request.
- `firmware_copy_status: 0x00000000`.
- `firmware_plan_status: 0x00000000`.
- `firmware_plan: modules=1 blocks=19 selected=19 copy=0`.
- `firmware_plan_debug: stage=4294967295 cursor=701694`.

Interpretation:

- The firmware parser now walks the entire `fw_sst_22a8.bin` image in
  dry-run mode.
- The earlier `Invalid Argument` result after parser hardening was caused by
  our local SST header layout bug, not by bad firmware.
- This is the first clean parser checkpoint after the page-fault series.

Next target step:

- Recheck the two denied DDR windows:
  - `copy-ddr 2 4096 40960`
  - `copy-ddr 2 4096 45056`
- If both return without a crash, try a non-overlapping probe at
  `copy-ddr 2 4096 49152`.

### 2026-05-17 - DDR window after denied range survives

Target result with `2026-05-17-fw-header-size-1`:

- `copy-ddr 2 4096 40960` returned `Operation not allowed`.
- `copy-ddr 2 4096 45056` returned `Operation not allowed`.
- Both denied windows showed:
  - `firmware_plan_status: 0x00000000`
  - `firmware_plan: modules=1 blocks=19 selected=1 copy=1`
  - `firmware_map_status: 0x8000000d`
  - `shim_reset_status: 0x00000000`

The first non-overlapping window was then tested:

- `map-only-ddr 2 4096 49152` succeeded.
- `copy-ddr 2 4096 49152` succeeded.
- Final physical progress reached approximately `0x20027580`.
- Target remained reachable by ping.

Interpretation:

- The known unsafe DDR window is still bounded by the denylist.
- The next 4 KiB DDR slice after that denylist is writable after reset.
- The parser-header fix was required before this could be tested reliably.

### 2026-05-17 - Map-only DDR fault at next window

Next attempted rung:

- `map-only-ddr 2 4096 53248`

Result:

- The helper did not return.
- Follow-up ping failed.

Computed range:

- Block 2 base DDR offset: `0x0001a580`.
- Probe byte offset: `0x0000d000`.
- Probe DDR offset: `0x00027580`.
- Probe physical start: `0x20027580`.
- Probe physical end: `0x20028580`.

Interpretation:

- This was a map-only request, so the unsafe behavior is not limited to MMIO
  writes.
- The driver must reject known DDR fault windows before mapping, not just before
  writing.

Local source update prepared:

- Build tag prepared: `2026-05-17-ddr-map-deny-1`.
- Added a second DDR fault window:
  `0x00027580..0x00028580`.
- Moved DDR access denylist validation before mapping so both `map-only-ddr`
  and `copy-ddr` reject known unsafe ranges.
- Kept DDR selected-window access capped to 4 KiB.

Target result with `2026-05-17-ddr-map-deny-1`:

- Build tag confirmed.
- Retried `map-only-ddr 2 4096 53248`.
- Driver returned `Operation not allowed`.
- `firmware_plan_status: 0x00000000`.
- `firmware_map_status: 0x8000000d`.
- `firmware_copy_physical: 0x0000000000000000`.
- Target remained reachable by ping.

Interpretation:

- Known DDR map-fault windows are now blocked before mapping.
- The second fault window is correctly represented in the driver safety gate.

### 2026-05-17 - DDR window after second denied range survives

Target result with `2026-05-17-ddr-map-deny-1`:

- `map-only-ddr 2 4096 57344` succeeded.
- `copy-ddr 2 4096 57344` succeeded.
- Final progress reached approximately `0x20029580`.
- Target remained reachable by ping.

Interpretation:

- The 4 KiB slice immediately after the second denied map-fault window is
  usable.
- Current known unsafe DDR windows for block 2 are:
  - `0x00024580..0x00026580`
  - `0x00027580..0x00028580`

Additional safe 4 KiB block 2 probes with `2026-05-17-ddr-map-deny-1`:

- `map-only-ddr 2 4096 61440` succeeded.
- `copy-ddr 2 4096 61440` succeeded.
- `map-only-ddr 2 4096 65536` succeeded.
- `copy-ddr 2 4096 65536` succeeded.
- `map-only-ddr 2 4096 69632` succeeded.
- `copy-ddr 2 4096 69632` succeeded.
- `map-only-ddr 2 4096 73728` succeeded.
- `copy-ddr 2 4096 73728` succeeded.
- `map-only-ddr 2 4096 77824` succeeded.
- `copy-ddr 2 4096 77824` succeeded.
- `map-only-ddr 2 4096 81920` succeeded.
- `copy-ddr 2 4096 81920` succeeded.
- `map-only-ddr 2 4096 86016` succeeded.
- `copy-ddr 2 4096 86016` succeeded.
- `map-only-ddr 2 4096 90112` succeeded.
- `copy-ddr 2 4096 90112` succeeded.
- `map-only-ddr 2 4096 94208` succeeded.
- `copy-ddr 2 4096 94208` succeeded.
- `map-only-ddr 2 4096 98304` succeeded.
- `copy-ddr 2 4096 98304` succeeded.
- `map-only-ddr 2 4096 102400` succeeded.
- `copy-ddr 2 4096 102400` succeeded.
- `map-only-ddr 2 4096 106496` succeeded.
- `copy-ddr 2 4096 106496` succeeded.
- `map-only-ddr 2 4096 110592` succeeded.
- `copy-ddr 2 4096 110592` succeeded.
- `map-only-ddr 2 4096 114688` succeeded.
- `copy-ddr 2 4096 114688` succeeded.
- `map-only-ddr 2 4096 118784` succeeded.
- `copy-ddr 2 4096 118784` succeeded.
- `map-only-ddr 2 4096 122880` succeeded.
- `copy-ddr 2 4096 122880` succeeded.
- `map-only-ddr 2 4096 126976` succeeded.
- `copy-ddr 2 4096 126976` succeeded.
- `map-only-ddr 2 4096 131072` succeeded.
- `copy-ddr 2 4096 131072` succeeded.
- `map-only-ddr 2 4096 135168` succeeded.
- `copy-ddr 2 4096 135168` succeeded.
- `map-only-ddr 2 4096 139264` succeeded.
- `copy-ddr 2 4096 139264` succeeded.
- `map-only-ddr 2 4096 143360` succeeded.
- `copy-ddr 2 4096 143360` succeeded.
- `map-only-ddr 2 4096 147456` succeeded.
- `copy-ddr 2 4096 147456` succeeded.
- `map-only-ddr 2 4096 151552` succeeded.
- `copy-ddr 2 4096 151552` succeeded.
- `map-only-ddr 2 4096 155648` succeeded.
- `copy-ddr 2 4096 155648` succeeded.
- `map-only-ddr 2 4096 159744` succeeded.
- `copy-ddr 2 4096 159744` succeeded.
- `map-only-ddr 2 4096 163840` succeeded.
- `copy-ddr 2 4096 163840` succeeded.
- `map-only-ddr 2 4096 167936` succeeded.
- `copy-ddr 2 4096 167936` succeeded.
- `map-only-ddr 2 4096 172032` succeeded.
- `copy-ddr 2 4096 172032` succeeded.
- `map-only-ddr 2 4096 176128` succeeded.
- `copy-ddr 2 4096 176128` succeeded.
- `map-only-ddr 2 4096 180224` succeeded.
- `copy-ddr 2 4096 180224` succeeded.
- `map-only-ddr 2 4096 184320` succeeded.
- `copy-ddr 2 4096 184320` succeeded.
- `map-only-ddr 2 4096 188416` succeeded.
- `copy-ddr 2 4096 188416` succeeded.
- `map-only-ddr 2 4096 192512` succeeded.
- `copy-ddr 2 4096 192512` succeeded.
- `map-only-ddr 2 4096 196608` succeeded.
- `copy-ddr 2 4096 196608` succeeded.
- `map-only-ddr 2 4096 200704` succeeded.
- `copy-ddr 2 4096 200704` succeeded.
- `map-only-ddr 2 4096 204800` succeeded.
- `copy-ddr 2 4096 204800` succeeded.
- `map-only-ddr 2 4096 208896` succeeded.
- `copy-ddr 2 4096 208896` succeeded.

Next unsafe map-only window:

- `map-only-ddr 2 4096 212992` printed `MAP 212992`.
- The helper did not print acceptance.
- Follow-up ping failed.

Computed range:

- Block 2 base DDR offset: `0x0001a580`.
- Probe byte offset: `0x00034000`.
- Probe DDR offset: `0x0004e580`.
- Probe physical start: `0x2004e580`.
- Probe physical end: `0x2004f580`.

Local source update prepared:

- Build tag prepared: `2026-05-17-ddr-map-deny-2`.
- Added a third DDR pre-map deny window:
  `0x0004e580..0x0004f580`.

Target result with `2026-05-17-ddr-map-deny-2`:

- Build tag confirmed.
- Retried `map-only-ddr 2 4096 212992`.
- Driver returned `Operation not allowed`.
- `firmware_plan_status: 0x00000000`.
- `firmware_map_status: 0x8000000d`.
- `firmware_copy_physical: 0x0000000000000000`.
- Target remained reachable by ping.

Interpretation:

- The third map-fault window is now correctly blocked before mapping.

Post-third-deny safe probes:

- `map-only-ddr 2 4096 217088` succeeded.
- `copy-ddr 2 4096 217088` succeeded.
- `map-only-ddr 2 4096 221184` succeeded.
- `copy-ddr 2 4096 221184` succeeded.
- `map-only-ddr 2 4096 225280` succeeded.
- `copy-ddr 2 4096 225280` succeeded.
- `map-only-ddr 2 4096 229376` succeeded.
- `copy-ddr 2 4096 229376` succeeded.
- `map-only-ddr 2 4096 233472` succeeded.
- `copy-ddr 2 4096 233472` succeeded.
- `map-only-ddr 2 4096 237568` succeeded.
- `copy-ddr 2 4096 237568` succeeded.
- `map-only-ddr 2 4096 241664` succeeded.
- `copy-ddr 2 4096 241664` succeeded.
- `map-only-ddr 2 4096 245760` succeeded.
- `copy-ddr 2 4096 245760` succeeded.

Safe failure window:

- `map-only-ddr 2 4096 249856` returned `Bad address`.
- `firmware_map_status: 0x80001301`.
- `firmware_copy_physical: 0x0000000020057580`.
- Target remained reachable by ping.

Additional safe probes:

- `map-only-ddr 2 4096 253952` succeeded.
- `copy-ddr 2 4096 253952` succeeded.
- `map-only-ddr 2 4096 258048` succeeded.
- `copy-ddr 2 4096 258048` succeeded.
- `map-only-ddr 2 4096 262144` succeeded.
- `copy-ddr 2 4096 262144` succeeded.
- `map-only-ddr 2 4096 266240` succeeded.
- `copy-ddr 2 4096 266240` succeeded.
- `map-only-ddr 2 4096 270336` succeeded.
- `copy-ddr 2 4096 270336` succeeded.
- `map-only-ddr 2 4096 274432` succeeded.
- `copy-ddr 2 4096 274432` succeeded.
- `map-only-ddr 2 4096 278528` succeeded.
- `copy-ddr 2 4096 278528` succeeded.
- `map-only-ddr 2 4096 282624` succeeded.
- `copy-ddr 2 4096 282624` succeeded.
- `map-only-ddr 2 4096 286720` succeeded.
- `copy-ddr 2 4096 286720` succeeded.
- `map-only-ddr 2 4096 290816` succeeded.
- `copy-ddr 2 4096 290816` succeeded.
- `map-only-ddr 2 4096 294912` succeeded.
- `copy-ddr 2 4096 294912` succeeded.
- `map-only-ddr 2 4096 299008` succeeded.
- `copy-ddr 2 4096 299008` succeeded.
- `map-only-ddr 2 4096 303104` succeeded.
- `copy-ddr 2 4096 303104` succeeded.
- `map-only-ddr 2 4096 307200` succeeded.
- `copy-ddr 2 4096 307200` succeeded.
- `map-only-ddr 2 4096 311296` succeeded.
- `copy-ddr 2 4096 311296` succeeded.

Fourth unsafe map-only window:

- `map-only-ddr 2 4096 315392` printed `MAP 315392`.
- The helper did not print acceptance.
- Follow-up ping failed.

Computed range:

- Block 2 base DDR offset: `0x0001a580`.
- Probe byte offset: `0x0004d000`.
- Probe DDR offset: `0x00067580`.
- Probe physical start: `0x20067580`.
- Probe physical end: `0x20068580`.

Local source update prepared:

- Build tag prepared: `2026-05-17-ddr-map-deny-3`.
- Added fourth DDR pre-map deny window:
  `0x00067580..0x00068580`.
- Refactored the crash-class DDR deny windows into a centralized table used by
  the pre-map validation path.

Interpretation:

- After the second denied window, several consecutive 4 KiB slices are both
  mappable and writable after reset.
- The fault pattern looks more like scattered unsafe pages in the ACPI DDR
  resource than a single continuous bad tail.

### 2026-05-17 - Public documentation search findings

Intel Braswell documentation found:

- Intel public document page:
  `N-series Intel Pentium Processors and Intel Celeron Processors: Datasheet
  Volume 1 of 3`, document ID `332092`.
- Intel public document page:
  `N-series Intel Pentium Processors and Intel Celeron Processors: Datasheet
  Volume 2 of 3`, document ID `332093`.
- The Volume 1 text is highly relevant to Terra:
  - The LPE audio block has three SSP/I2S ports.
  - SSP2 exists as one of the audio serial ports.
  - The LPE core has 80 KiB instruction CCM, 160 KiB data CCM, 4 KiB mailbox
    memory, and access to external DRAM.
  - The audio subsystem uses IPC between the SoC processor core and the LPE.
  - The SSP blocks support I2S/PCM payloads and DMA.
  - The document explicitly says LPE firmware must reside in BIOS-reserved
    stolen memory on 512 MiB boundaries below 3 GiB, and that the firmware is
    about 1 MiB.

Driver implications:

- Our current crash-window map strongly suggests that the ACPI LPEA DDR
  resource is not a normal safe RAM-like region from Haiku's point of view.
- The final loader should not rely on blind physical mappings into arbitrary
  pieces of that ACPI DDR resource.
- The better long-term direction is:
  - identify the firmware/stolen memory base intended by firmware or ACPI,
  - reserve or own that range explicitly,
  - copy into a known safe kernel-owned or firmware-owned staging area,
  - program the DSP-visible DDR base only after the host-side memory ownership
    story is clear.
- The current denylist remains useful as a safety harness for bring-up, but it
  should not become the final architecture.

Intel LPE/SSP clocking notes found:

- The public Braswell Volume 1 documentation describes SSP clocks and an LPE
  M/N divider.
- Example M/N values include common 48 kHz-derived clocks, including
  48 kHz, 48k x 24, 48k x 32, 48k x 64, and 48k x 400.
- This supports our ChromeOS-derived assumption that Terra wants a 48 kHz SSP2
  path, but the exact M/N and SSP register programming still need to come from
  Linux/ChromeOS source or Volume 3 register documentation.

Realtek codec documentation found:

- ALC5645 public datasheet mirrors are available and are relevant because the
  Linux driver family treats RT5645/RT5650 closely together.
- The ALC5645 datasheet documents:
  - I2S1/I2S2 system clocks at 256 * Fs,
  - PLL source selection from MCLK, BCLK1, or BCLK2,
  - BCLK/LRCK ratio configuration through codec registers,
  - ASRC support when MCLK and BCLK are asynchronous.
- ALC5650-specific datasheet search mostly points to ALC5651/related codec
  material, not a clean official RT5650 public PDF.

Useful links:

- Intel Braswell datasheet volume 1 page:
  `https://www.intel.com/content/www/us/en/content-details/332092/n-series-intel-pentium-processors-and-intel-celeron-processors-datasheet-volume-1-of-3.html`
- Intel Braswell datasheet volume 2 page:
  `https://www.intel.com/content/www/us/en/content-details/332093/n-series-intel-pentium-processors-and-intel-celeron-processors-datasheet-volume-2-of-3.html`
- Public copy of Braswell datasheet volume 1 with searchable LPE chapter:
  `https://www.mouser.com/pdfdocs/pentium-celeron-n-series-datasheet-vol-1-2.pdf`
- ALC5645 datasheet mirror:
  `https://www.alldatasheet.com/datasheet-pdf/pdf/1132329/REALTEK/ALC5645.html`
- ALC5645 clock/PLL page:
  `https://www.alldatasheet.com/html-pdf/1132329/REALTEK/ALC5645/11161/32/ALC5645.html`

### 2026-05-17 - Mailing-list and review archaeology

ALSA/Linux SST ACPI resource handling:

- Current Linux `sound/soc/intel/atom/sst/sst_acpi.c` maps the DDR resource
  from ACPI resource index 2 for the normal Bay Trail/Cherry Trail/Braswell
  `808622A8` path.
- Linux stores:
  - `ctx->ddr_base = rsrc->start`
  - `ctx->ddr_end = rsrc->end`
  - `ctx->ddr = devm_ioremap(..., ctx->ddr_base, resource_size(rsrc))`
- The same file describes the LPE viewpoint addresses separately:
  - IRAM: `0xff2c0000..0xff2d4000`
  - DRAM: `0xff300000..0xff320000`
  - IMR/DDR DSP-view virtual range: `0xc0000000..0xc01fffff`
  - SSP2: `0xff2a2000`
- The Linux loader parses the firmware into a memcpy list and, for DDR blocks,
  computes the destination as `ctx->ddr + block->ram_offset`.
- The Linux loader then uses `__iowrite32_copy()` through `memcpy32_toio()`.

Mailing-list clues:

- An ALSA-devel thread about Cherry Trail and NAU8824 included stock Android
  logs from a working device. Those logs are structurally similar to Terra:
  - `snd_intel_sst: LPE base: 0x91600000 size:0x200000`
  - `IRAM base: 0x916c0000`
  - `DRAM base: 0x91700000`
  - `SHIM base: 0x91740000`
  - `Mailbox base: 0x91744000`
  - `DDR base: 0x20000000`
  - `Requesting FW fw_sst_22a8.bin now`
  - `nau8824-aif1 <-> ssp2-port mapping ok`
- In that same thread, Pierre-Louis Bossart summarized the bring-up process:
  - find/port codec driver sources,
  - add ACPI support to the codec driver from DSDT HID,
  - add a machine driver from existing examples and reference it from
    `sst_acpi`,
  - add `asound.state` or UCM values for the relevant registers.

BIOS/ACPI variability:

- ALSA-devel Baytrail audio-fix discussions explicitly call out BIOS issues and
  different ACPI resource/IRQ indexes on related Atom platforms.
- A later stable-kernel patch for `LPE0F28` says some old Android factory OS
  tablets use a different ACPI HID and a different IO-memory resource layout.
  That patch is not Terra's exact path, but it reinforces that the SST ACPI
  resource indexes are platform-firmware dependent and should be captured from
  the live target rather than guessed.

ChromeOS RT5650 UCM evidence:

- ChromiumOS review `264830` added `chtrt5650` UCM for Strago.
- The review says it was for Realtek 5650 support, originally from Intel, and
  was verified after multiple patch sets.
- The merged ChromeOS UCM for `chtrt5650` provides practical route values:
  - DSP-side routes such as `codec_out0 mix 0 pcm0_in Switch`,
    `media0_out mix 0 media1_in Switch`, and the corresponding capture path.
  - Codec-side output routes through DAC1, speaker mixer, headphone mixer, and
    external speaker/headphone switches.
  - Capture routes using `Stereo1 DMIC Mux`, `Stereo1 ADC2 Mux`,
    `I2S2 Func Switch`, and `RT5650 IF1 ADC Mux`.

Driver implications:

- Linux expects the whole ACPI DDR resource to be mapped up front. Haiku is
  faulting or rejecting scattered windows inside the same nominal resource.
- That difference is now the central bring-up problem, not the RT5650 route.
- Next evidence-first target step should be to dump the Haiku physical memory
  map around `0x20000000..0x20200000` and compare it with the LPEA `_CRS`
  resource. If Haiku marks pieces of that range as normal RAM, reserved RAM, or
  unavailable, the driver must not blindly map/copy those pages.
- Add a driver report section that lists ACPI DDR base/end, Haiku memory-map
  classification for each 4 KiB page in the DDR resource, and whether each page
  is denied, map-failed, or probe-safe.

Useful links:

- Linux SST ACPI resource mapping:
  `https://codebrowser.dev/linux/linux/sound/soc/intel/atom/sst/sst_acpi.c.html`
- Linux SST firmware loader:
  `https://codebrowser.dev/linux/linux/sound/soc/intel/atom/sst/sst_loader.c.html`
- Linux SST firmware header/layout definitions:
  `https://codebrowser.dev/linux/linux/sound/soc/intel/atom/sst/sst.h.html`
- ALSA-devel Cherry Trail NAU8824 discussion:
  `https://mailman.alsa-project.org/hyperkitty/list/alsa-devel%40alsa-project.org/thread/IAL3JPZE2RNTQ4XWGMCEPHZB45JBXAAI/`
- ALSA-devel Baytrail audio fixes:
  `https://mailman.alsa-project.org/hyperkitty/list/alsa-devel%40alsa-project.org/thread/Y4MX5R3ZFIVM3ILK4ASUQ7NZENGNLD2V/`
- Stable-kernel LPE0F28 resource-layout patch:
  `https://www.spinics.net/lists/kernel/msg5431799.html`
- ChromiumOS Strago `chtrt5650` UCM review:
  `https://groups.google.com/a/chromium.org/g/chromium-os-reviews/c/trj5L26te-0/m/xnsVxUKOIcoJ`
- ChromeOS `chtrt5650` UCM:
  `https://chromium.googlesource.com/chromiumos/overlays/board-overlays.git/+/master/overlay-ultima/chromeos-base/chromeos-bsp-ultima/files/audio-config/ucm-config/chtrt5650/HiFi.conf`

## 2026-05-17: Developer-list and community evidence pass

This pass looked specifically for mailing-list, review-thread, and community
bring-up evidence for Braswell/Cherry Trail plus RT5650/ALC5650 systems. The
intent is not to copy Linux, but to identify the invariants that Linux and
ChromeOS had to learn the hard way before we do any more risky Haiku writes.

New evidence:

- ALSA-devel original 2015 `cht_bsw_rt5645` machine-driver patch says the
  driver was added for Cherry Trail and Braswell platforms with RT5645. The
  same patch contains the early reference path we have already been using:
  19.2 MHz platform MCLK, PLL output `sample_rate * 512`, ASRC clock source
  `clk_i2s1_asrc`, 48 kHz/stereo/S24_LE, DSP_B, inverted BCLK, SSP2, AIF1,
  4 TDM slots, 24-bit slot width.
  Source: https://mailman.alsa-project.org/pipermail/alsa-devel/2015-February/087447.html

- ALSA-devel RT5650 codec-support patch from January 2015 identifies RT5650
  device ID `0x6419`, adds the RT5650-specific public register `0x2d`
  (`RT5650_A_DAC_SOUR`), marks RT5650 button/jack registers `0xdf` and `0xe0`,
  adds an RT5650 init patch `{ 0xf6, 0x0100 }`, and uses a different headphone
  depop/unmute path for RT5650 by writing `RT5645_DEPOP_M3 = 0x0737`.
  These are codec-side facts we should keep separate from the SST firmware
  crash work, but they matter once we start route/playback.
  Source: https://mailman.alsa-project.org/hyperkitty/list/alsa-devel%40alsa-project.org/thread/R33JSR5EQS6ZOX3KNRLROCCM45Q6GU3J/

- Current Linux `cht_bsw_rt5645.c` carries a Strago-family DMI quirk:
  `DMI_PRODUCT_FAMILY == "Intel_Strago"` selects `CHT_RT5645_PMC_PLT_CLK_0`.
  The driver then uses `pmc_plt_clk_0` for codec MCLK instead of the default
  `pmc_plt_clk_3`. This is directly relevant to the ASUS C202S/Terra family,
  because the machine is Strago-family ChromeOS hardware. When we implement
  codec clocking on Haiku, we should treat `pmc_plt_clk_0` as the likely MCLK
  source and make this visible in reports before enabling any clock.
  Source: https://codebrowser.dev/linux/linux/sound/soc/intel/boards/cht_bsw_rt5645.c.html

- The Linux Strago clock quirk came from an ALSA-devel patch by Sam McNally.
  The patch description says Strago Chromebooks use `pmc_plt_clk_0` for codec
  MCLK and that using the wrong clock caused audio problems, including white
  noise with some digital microphones. This turns the clock choice from a
  generic Linux detail into a board-family requirement.
  Source: https://mailman.alsa-project.org/hyperkitty/list/alsa-devel%40alsa-project.org/2019/10/?count=25&page=14

- Current Linux `rt5645.c` has Braswell/Google platform data for RT5645/RT5650:
  Google/Strago maps to `intel_braswell_platform_data`, with `dmic1_data_pin`
  disabled, `dmic2_data_pin = RT5645_DMIC_DATA_IN2P`, and `jd_mode = 3`.
  These are low-risk codec configuration hints for jack/mic work after the DSP
  path is stable.
  Source: https://android.googlesource.com/kernel/common/+/dd4cef47bd28d9b458ce03815d74cbcede2162f8/sound/soc/codecs/rt5645.c

- A 2024 ChromeOS/coreboot RT5645 ACPI driver references `ALC5650 DataSheet
  Rev 0.93`, declares `_HID` `10EC5650`, emits `_DSD` properties including
  `realtek,jd-mode`, `hp-detect-gpios`, and `cbj-sleeve-gpios`, and explicitly
  hides the device from Microsoft Windows. This is newer than Terra, so it is
  not Terra authority, but it confirms that Realtek/ChromeOS still model the
  chip as RT5645-family with RT5650 HID and ACPI GPIO/jack metadata.
  Source: https://chromium.googlesource.com/chromiumos/third_party/coreboot/+/9a9134d22e8418ddd9fda134425c03f506378c0e

- Chrultrabook community reports specifically say an ASUS Intel_Strago design
  with RT5650 works on Linux, appears as `i2c-10EC5650:00`, and becomes ALSA
  card `chtrt5650`. This is not a primary driver source, but it is a useful
  sanity check that our target family is not exotic or uniquely unsupported.
  Source: https://forum.chrultrabook.com/t/regarding-end-of-life-chromebook-firmware-update/2525

- WeirdTreeThing's `chromebook-linux-audio` project is a userland/Linux distro
  support script, not a hardware spec. The useful evidence is that modern
  Chromebook Linux bring-up still needs board-specific audio policy and often
  forces the Intel DSP driver path. Its common SST config sets
  `options snd_intel_dspcfg dsp_driver=2`.
  Source: https://github.com/WeirdTreeThing/chromebook-linux-audio
  Source: https://raw.githubusercontent.com/WeirdTreeThing/chromebook-linux-audio/main/conf/common/snd-sst.conf

Immediate driver implications:

- Keep the SST firmware-copy work gated and do not mix it with codec clock or
  route writes. The page-fault problem is still in DDR/resource handling, not
  in RT5650 routing.
- Add a read-only report for Terra/Strago clock evidence before any codec MCLK
  enable path. The report should say the Linux reference quirk expects
  `pmc_plt_clk_0`, not `pmc_plt_clk_3`.
- When codec routing resumes, prefer the Linux RT5650 path: RT5650 ID `0x6419`,
  `10EC5650`, AIF1 unless ACPI/board evidence says otherwise, SSP2, 4x24 TDM,
  `jd_mode = 3`, DMIC2 on IN2P, and the RT5650-specific depop value.
- The Windows-driver trail is looking less promising as source material. The
  better Windows clue is actually negative: newer ChromeOS/coreboot explicitly
  hides RT5650 ACPI devices from Microsoft Windows, and a TI forum thread also
  claims Realtek ALC5650 I2S did not have Windows support in that design space.
  Treat Windows packages as metadata-only hints if found, not as a likely source
  of public implementation detail.

## 2026-05-17: Terra firmware branch evidence

This pass checked the actual ChromeOS/coreboot Terra firmware branch rather
than only generic Strago/Linux material.

Terra branch checked:

- `firmware-terra-7287.154.B`
- Commit shown by Gitiles: `60976f8d34b4014fe6a9b81df6d51898aebef526`
- Source root: https://chromium.googlesource.com/chromiumos/third_party/coreboot/+/refs/heads/firmware-terra-7287.154.B/src/mainboard/google/terra/

Terra-specific facts:

- `devicetree.cb` enables the LP Engine Audio PCI device at `00:15.0`
  (`8086:22a8`) and sets `PcdEnableLpe = 1` plus `lpe_acpi_mode = 1`.
- `devicetree.cb` sets LPE codec clock source to 19.2 MHz and codec clock
  number to `0`, documented in-tree as `PMC_PLT_CLK[0]`.
- `devicetree.cb` enables I2C5 and I2C6, and the codec appears under I2C5.
- `acpi/mainboard.asl` declares the Realtek codec device under `\_SB.I2C5`
  as `Device (RTEK)`, with `_HID`, `_CID`, `_DDN`, `_UID = 1`, and a CRS
  containing an I2C serial bus plus jack-detect GPIO interrupt.
- `acpi/mainboard.asl` reports codec `_STA = 0xF`, so the codec is intended
  to be visible/enabled to the OS.
- `onboard.h` sets:
  - `AUDIO_CODEC_HID = "10EC5650"`
  - `AUDIO_CODEC_CID = "10EC5650"`
  - `AUDIO_CODEC_I2C_ADDR = 0x1A`
  - `JACK_DETECT_GPIO_INDEX = 95`
  - `BOARD_I2C5_DATA_HOLD_TIME = 0x1E`
  - `BOARD_I2C6_DATA_HOLD_TIME = 0x1E`

Sources:

- https://chromium.googlesource.com/chromiumos/third_party/coreboot/+/refs/heads/firmware-terra-7287.154.B/src/mainboard/google/terra/devicetree.cb
- https://chromium.googlesource.com/chromiumos/third_party/coreboot/+/refs/heads/firmware-terra-7287.154.B/src/mainboard/google/terra/acpi/mainboard.asl
- https://chromium.googlesource.com/chromiumos/third_party/coreboot/+/refs/heads/firmware-terra-7287.154.B/src/mainboard/google/terra/onboard.h

Immediate implications:

- For Terra, `pmc_plt_clk_0` is no longer just a later Linux DMI quirk. It is
  the board firmware's declared LPE codec clock.
- Any Haiku codec-clock path should report and use clock index 0 for Terra.
- Codec discovery/reporting should cross-check the live ACPI/I2C facts against
  the firmware reference: I2C5, address `0x1a`, HID/CID `10EC5650`, jack GPIO
  index `95`.
- The codec side and the SST DDR/page-fault side should remain separate. These
  Terra facts help route and clock the codec later, but they do not explain the
  DDR mapping holes by themselves.

## 2026-05-17: Terra LPE firmware-memory authority

The matching Terra-era coreboot SoC code explains the LPE firmware memory
resource directly.

Reference files:

- `src/soc/intel/braswell/lpe.c`
- `src/soc/intel/braswell/acpi/lpe.asl`

Facts from `lpe.c`:

- The LPE audio device needs 1 MiB of reserved memory aligned to a 512 MiB
  address.
- Terra-era coreboot reserves `1 MiB @ 512 MiB`:
  - `FIRMWARE_PHYS_BASE = (512 << 20)` => `0x20000000`
  - `FIRMWARE_PHYS_LENGTH = (1 << 20)` => `0x00100000`
- The firmware resource is represented by PCI config/resource index `0xa8`.
- During init, coreboot writes the firmware base and size to PCI config
  registers `0xa8` and `0xac`.
- Coreboot also mirrors the firmware base and size into LPE BAR0 MMIO offsets
  `0x144000` and `0x144004`.
- `lpe_read_resources()` creates a reserved RAM resource for the firmware
  window with `reserved_ram_resource()`.

Facts from `acpi/lpe.asl`:

- ACPI device is `LPEA`.
- `_HID` and `_CID` are `808622A8`.
- `_CRS` publishes three fixed memory resources:
  - BAR0: 2 MiB
  - BAR1: 4 KiB
  - BAR2 / firmware memory: 1 MiB
- The firmware-memory resource base is filled from global NVS field `LPFW`.
- `LPEA._PR0` references power resource `PLPE`.
- `PLPE` toggles bits at BAR1 offset `0x84` for LPE power state.

Sources:

- https://chromium.googlesource.com/chromiumos/third_party/coreboot/+/refs/heads/firmware-terra-7287.154.B/src/soc/intel/braswell/lpe.c
- https://chromium.googlesource.com/chromiumos/third_party/coreboot/+/refs/heads/firmware-terra-7287.154.B/src/soc/intel/braswell/acpi/lpe.asl

Immediate implications:

- Our observed DDR base `0x20000000` is exactly Terra/coreboot's intended LPE
  firmware window, not a guessed Linux convention.
- The valid published firmware window is only `0x20000000..0x20100000`, even
  though Linux DSP virtual constants sometimes describe a larger IMR/DDR DSP
  aperture. Haiku should not map or write beyond the ACPI/coreboot 1 MiB
  firmware resource.
- The selected DDR-copy offsets that crashed are inside the published 1 MiB
  window, so the problem is probably not simply an out-of-range address. More
  likely candidates are Haiku physical-memory ownership, cache/type mapping,
  page reservation handling, or needing a different kernel mapping API for
  reserved RAM than the one we are using.
- Before more DDR copy probes, add a read-only memory-map diagnostic for every
  4 KiB page in `0x20000000..0x20100000`, showing whether Haiku considers each
  page RAM, reserved RAM, unavailable, already mapped, or otherwise special.
  That report should be generated without mapping the pages.

## 2026-05-17: Driver aligned to Terra firmware window

Local source change made after the Terra/coreboot evidence pass:

- Build tag updated to `2026-05-17-terra-fw-window-1`.
- `TERRASOUND_LPE_SRAM_LENGTH` changed from `0x00200000` to `0x00100000` to
  match Terra coreboot's published LPE firmware resource.
- Added named constants for Terra firmware resource index `0xa8`, codec clock
  index `PMC_PLT_CLK[0]`, codec controller `I2C5`, and jack GPIO index `95`.
- Legacy read-only report now prints the Terra/coreboot reference facts so a
  target capture shows exactly which firmware evidence baseline is installed.

No target install or reboot has been done for this source change yet.

## 2026-05-17: Non-Linux/non-ChromeOS FOSS driver source survey

Goal: find useful open source driver code outside Linux and ChromeOS before more
risky Terra hardware experiments.

### Direct Terra/RT5650 Cherry Trail result

No direct non-Linux/non-ChromeOS FOSS driver was found for the ASUS C202S audio
path as of this pass. In particular, quick source-oriented searches did not turn
up a usable RT5650/10EC5650/808622A8 implementation in official Fuchsia,
Zephyr, U-Boot, EDK2, Haiku, FreeBSD, OpenBSD, NetBSD, illumos, or ReactOS
source trees.

This does not prove none exists, but it lowers the odds that there is a mature
portable driver we can simply study and mirror.

### Strong adjacent FOSS reference: FreeBSD acpi_intel_sst

Repository: https://github.com/spagu/acpi_intel_sst

This is a BSD-licensed FreeBSD Intel SST driver for Haswell/Broadwell systems.
It is not Terra-compatible. Its README explicitly marks Cherry Trail
`fw_sst_22a8.bin` as unsupported, and its register/memory model targets the
older catpt/IntcSST2 path rather than Braswell/Cherry Trail LPE audio.

It is still valuable because it shows how another kernel structures SST bring-up
without relying on Linux internals:

* Firmware loading is isolated from ordinary device reads.
* Firmware block extents are checked before copy.
* Firmware copy uses 32-bit MMIO writes. The source comments warn that Intel PCH
  SRAM controllers may not support sub-DWORD MMIO writes.
* IPC senders are serialized with a dedicated send mutex and a separate IPC
  state lock.
* IPC waits have explicit timeout paths.
* SSP/I2S setup is separated from firmware loading and IPC.
* DMA/ring handling is a later, separately owned subsystem rather than mixed
  into firmware bring-up.

Driver lesson for Terra: we should keep the same shape, but not the same
constants. The 32-bit-write warning is especially relevant because many of our
panics have happened in firmware-copy paths. For MMIO firmware ingress, Terra
should avoid byte stores and use bounded dword writes with a carefully handled
final partial word.

### Windows-side FOSS references

CoolStar publishes several Windows driver source repositories that are useful as
style and bus-interface references, but not as a direct C202S SST+RT5650 source:

* https://github.com/coolstar/rt5682
* https://github.com/coolstar/opengmaxcodec
* https://github.com/coolstar/sklhdaudbus
* https://github.com/coolstar/csaudioacp3x

The public RT5682 driver is an I2C/SPB Realtek codec driver. It demonstrates
Windows-side register read/write flow, PLL setup, jack-detect preparation, and
codec register tables for a related Realtek codec family. It should be treated
as a register-access architecture reference only, not as a source of RT5650
register values.

The public `sklhdaudbus` code is HDA/SKL-oriented, not the C202S Cherry Trail
I2S/SST path. The public AMD ACP pieces are likewise useful for structure and
KMDF style, but not for Terra constants.

The likely Chromebook Windows SST/SOF pieces appear to be distributed as driver
packages rather than as public source in this survey. Those packages may still be
useful as static metadata sources, but they should remain low-trust and must not
be executed or copied from.

### Actionable changes to our plan

* Add a Terra firmware-copy rule: only aligned 32-bit MMIO writes to LPE SRAM,
  with explicit handling for a trailing 1 to 3 bytes.
* Keep firmware parsing in a kernel-owned validated buffer before touching MMIO.
* Treat every firmware copy request as an operation with prerequisites, not as a
  side effect of a legacy write path.
* Add one IPC state object before boot-firmware work: send lock, state lock,
  busy flag, transaction id, deadline, last request, last response.
* Keep SSP2, route setup, stream allocation, and stream start as separate rungs.
* Do not port Broadwell catpt offsets, mailbox addresses, or reset bits from the
  FreeBSD driver. Only port the safety shape.
* Continue treating ChromeOS 3.18 plus Terra coreboot as authoritative for
  machine-specific constants.


## 2026-05-17: Dword-only firmware copy hardening

Build tag: `2026-05-17-dword-fw-copy-1`

Reason for the change: the non-Linux FOSS source survey found a FreeBSD Intel
SST firmware loader that explicitly warns against sub-dword MMIO writes to Intel
PCH SST SRAM. That matches the failure class we have been seeing: repeated page
faults and hard locks inside firmware-copy operations. The Terra driver should
therefore treat firmware ingress as a dword MMIO operation from end to end, not
as byte-addressable RAM.

Driver changes made in this pass:

* Added a central MMIO word-size definition: 4 bytes.
* Added `get_firmware_mmio_access_size()`, which rounds the payload length up to
  the dword-sized target access length and rejects arithmetic overflow.
* Kept `byteOffset` dword-aligned. A firmware-copy request may still start only
  on a dword boundary.
* Stopped requiring `byteLimit` and final payload size to be dword-aligned.
  Odd-sized tails are now represented as one final padded dword.
* Changed copy-window validation to validate the rounded target access size, not
  just the firmware payload byte count. This prevents a final padded dword from
  crossing the end of the known target memory region.
* Changed DDR safety checks to use the rounded access size. If the final padded
  dword would touch a known crash-class window, the request is rejected before
  mapping or writing.
* Changed the MMIO copy loop so every target write is a 32-bit store. Full words
  use four firmware bytes. The final 1 to 3 byte tail, if present, is packed into
  a zero-padded dword by `read_uint32_le_padded()`.
* Preserved progress reporting as payload progress rather than padded-target
  progress, so reports still describe how many firmware bytes were consumed.
* Kept map-only routed through the same rounded access validation so map-only
  cannot accidentally approve a range that a real write would reject.

Safety notes:

* This does not make DDR accesses magically safe. It only removes the byte-MMIO
  class of risk and makes the final dword explicit.
* The known DDR deny windows remain in force.
* No ordinary read path performs firmware writes.
* The firmware image is still copied into kernel-owned memory before parsing or
  hardware access.
* The next target test should not jump straight to audio. Confirm the build tag,
  run `validate-firmware`, and only then continue the small-rung ladder.

Local checks run before target upload:

* Direct MSYS2 GCC against real Haiku headers was attempted first. That is not a
  fair local lint target because the checked-out Haiku headers reject GCC 16 and
  depend on Haiku-specific generated/header environment details.
* A temporary local strict harness was created under `build/terra_strict_stubs`
  to let MSYS2 GCC syntax-check the Terra driver translation unit itself without
  host-header noise.
* MSYS2 UCRT GCC 16.1 strict syntax pass succeeded with:
  `-Wall -Wextra -Wpedantic -Werror -Wconversion -Wsign-conversion -Wshadow -Wformat=2 -Wnull-dereference -Wdouble-promotion -Woverloaded-virtual -Wold-style-cast -Wcast-align -Wcast-qual`.
* MSYS2 UCRT GCC 16.1 analyzer pass also succeeded with `-fanalyzer` plus the
  strict warning set and warnings-as-errors.

Target status:

* Haiku target build/install was not run in this pass because the target host was
  not yet back online when the local hardening and checks were completed.


## 2026-05-17: Haiku-native driver safety survey before next target step

Build tag after this pass: `2026-05-17-usercopy-read-1`

Reason for the pass: the Terra target has crashed far too many times during
bring-up. Before another hardware experiment, we compared this driver against
Haiku's own kernel-driver patterns for user/kernel boundaries, DMA buffers,
MMIO mapping, interrupts, and audio buffer exchange.

### Haiku patterns checked

* `audio/generic/multi.c` copies ioctl structures from userland with
  `user_memcpy()`, keeps original user pointers separate from kernel scratch
  buffers, validates user addresses for nested arrays, and returns
  `B_BAD_ADDRESS` on copy failure.
* `audio/hda/hda_multi_audio.cpp` uses `IS_USER_ADDRESS()` plus `user_memcpy()`
  before returning buffer descriptors to multi_audio callers. Its buffer exchange
  path copies the user-visible `multi_buffer_info` into a kernel local structure,
  updates that local structure under stream locks, then copies it back out with
  `user_memcpy()`.
* `power/pch_thermal/pch_thermal.cpp` builds a text report in a kernel stack
  buffer and then uses `user_memcpy()` to return it through `read()`. This is the
  closest pattern to Terra's diagnostic report path.
* `audio/hda/hda_controller.cpp` allocates DMA-visible areas with explicit lock
  constraints, checks `get_memory_map()`, sets uncached memory when needed, and
  tears down all areas on failure paths before returning.
* `audio/cmedia/cm.c` shows the old-style audio bring-up shape: allocate and
  validate DMA-safe memory first, disable card interrupts during setup, and only
  install interrupt handlers through a reference-counted path.
* `graphics/virtio/virtio_gpu.cpp` is not audio, but it is a good modern example
  of command-buffer ownership: allocate a locked kernel command area, get its
  physical address, protect command submission with a mutex, and use
  `user_memcpy()`/`user_strlcpy()` for ioctl boundaries.
* `graphics/intel_extreme/intel_extreme.cpp` uses an `AreaKeeper` pattern for
  MMIO/shared-area setup so failed initialization cannot leak mappings, and it
  masks/removes interrupts before unmapping registers during teardown.
* `audio/virtio/virtio_sound.cpp` is currently a very small device-manager
  skeleton, useful mainly as confirmation that incomplete audio drivers should
  publish only the pieces they can actually support.

### Immediate Terra change from the survey

The Haiku examples made one local bug class obvious: Terra's diagnostic read
paths used plain `memcpy()` to copy kernel reports into the caller's buffer.
Kernel driver read hooks receive userland pointers, and Haiku drivers avoid
writing those directly. Both Terra read paths now use `user_memcpy()` and return
`B_BAD_ADDRESS` if the user buffer cannot be copied to safely.

Changed paths:

* device-manager `terra_sound_read()`
* legacy devfs `legacy_read()`

This is intentionally boring, but it matters. It means even the harmless
read/report path follows Haiku's user-buffer boundary rules before we ask the
machine to run more risky SST operations.

### Safety lessons for the next target step

* Treat every user pointer as unsafe until copied with `user_memcpy()` or checked
  by the appropriate Haiku helper.
* Keep hardware-facing data in kernel-owned buffers. Userland may request an
  operation, but it must not remain the backing store while the driver parses or
  touches hardware.
* Keep MMIO mappings short-lived until we have a stable state machine, but make
  each mapping page-aligned and sized for the exact dword access range.
* For future DMA/ring work, follow HDA/C-Media style: allocate locked kernel
  areas, confirm physical contiguity or scatter/gather constraints with
  `get_memory_map()`, then program hardware.
* Do not enable or unmask interrupts until there is a real interrupt handler and
  a defined acknowledgement path. Haiku's established drivers either install the
  handler before enabling hardware interrupts or disable/mask interrupts during
  teardown.
* Use a command or IPC lock before any future mailbox work. Virtio GPU's command
  lock and the FreeBSD SST IPC send lock point to the same rule: only one command
  owner at a time.
* The next live target ladder remains deliberately small: install, reboot if
  needed, confirm the build tag, read the report, run `validate-firmware`, and
  stop. Do not map or copy DDR in the same first pass.

Local checks after the Terra change:

* MSYS2 UCRT GCC 16.1 strict syntax pass succeeded with warnings as errors.
* MSYS2 UCRT GCC 16.1 analyzer pass succeeded with `-fanalyzer` plus warnings as
  errors.


## 2026-05-17: Target build/install attempt after Haiku safety survey

Target host: `192.168.250.3`

### `2026-05-17-usercopy-read-1`

Local changes from the Haiku safety survey were uploaded to
`/boot/home/terra_sound_build/TerraSound.cpp` and built on the Haiku target with
strict warnings as errors.

Important target-build detail:

* Plain `jam -q terra_sound` in `/boot/home/terra_sound_build` does not rebuild
  the driver because that directory contains a Haiku source-tree Jamfile fragment
  rather than the full Haiku Jam rule environment.
* The working target build path remains direct compile/link.

First direct link mistake in this pass:

* `g++ -nostdlib -shared -o terra_sound.new TerraSound.o.new` produced a driver
  containing the new tag, but `objdump -p` showed no `_KERNEL_` dependency.
* After reboot, Haiku refused to publish the device and syslog reported:
  `elf_resolve_symbol: found symbol 'snprintf' in image 'kernel_x86_64' ... but wrong type`
  followed by `Could not load kernel add-on ... Symbol not found`.
* The driver was relinked correctly with:
  `g++ -nostdlib -shared -o terra_sound.new TerraSound.o.new /boot/system/develop/lib/_KERNEL_`.
* The corrected binary showed `NEEDED /boot/system/develop/lib/_KERNEL_` and was
  installed.

Post-reboot result with `2026-05-17-usercopy-read-1`:

* `/dev/audio/terra_sound/0` was published.
* A plain `cat /dev/audio/terra_sound/0 | head -80` did not return before the
  local telnet timeout.
* The host still responded to ping afterward and a later shell session worked.
* Syslog showed the corrected driver loaded.
* No firmware request was run.

Interpretation:

* The read/report path was still too risky because it appended live LPE MMIO
  snapshots. Even read-only MMIO mapping/dereferencing should not happen during
  an ordinary report read.

### `2026-05-17-no-read-mmio-1`

Local source change made after the read hang:

* Removed the live `append_lpe_mmio_snapshot()` call from the ordinary legacy
  report path.
* Left the snapshot helper in the source but marked it intentionally unused so it
  can return later behind an explicit diagnostic operation.
* Ordinary report reads now report stored driver state only; they do not map or
  read LPE SHIM/SSP/mailbox MMIO.

Checks before upload:

* Local MSYS2 GCC strict syntax pass: clean.
* Local MSYS2 GCC analyzer pass: clean.

Target build/install:

* Uploaded source to `/boot/home/terra_sound_build/TerraSound.cpp`.
* Direct strict target compile completed.
* Direct link included `/boot/system/develop/lib/_KERNEL_`.
* Installed binary at
  `/boot/home/config/non-packaged/add-ons/kernel/drivers/bin/terra_sound`.
* Installed binary contains `2026-05-17-no-read-mmio-1`.
* Installed binary imports `NEEDED /boot/system/develop/lib/_KERNEL_`.
* Previous `2026-05-17-usercopy-read-1` binary was backed up under
  `/boot/home/terra_sound_build/backups/terra_sound.usercopy-read-1`.

Current target status:

* Reboot requested with `shutdown -r -q -d 0`.
* Telnet dropped with the expected network abort when reboot began.
* The host did not respond to ping during a four-minute wait plus an additional
  two-minute wait.
* No post-reboot loaded-tag confirmation has been performed.
* `validate-firmware` was not run in this pass.

Next action when the host is reachable again:

* Confirm whether Haiku booted and Wi-Fi came back.
* Read only `/dev/audio/terra_sound/0` to confirm the loaded tag
  `2026-05-17-no-read-mmio-1`.
* If the read returns normally, run only `validate-firmware`.
* If the read still hangs, stop again and remove more from the ordinary read path
  before doing any firmware operation.


## 2026-05-17 - Safe reconnect and validate-firmware rung

Target state after Wi-Fi recovery:

- Telnet login works when the script waits for the shell before sending commands.
- A too-fast plink login attempt can concatenate the password and commands, causing Haiku `login` errors. Use slow staged input only.
- Installed driver report completed without a hang.
- Confirmed build tag: `2026-05-17-no-read-mmio-1`.
- Ordinary reads remain safe after removing live LPE MMIO snapshots from the report path.

Validation command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    validate-firmware
```

Result:

- Helper accepted the request.
- Firmware bytes: `701694`.
- Flags: `0x01000000` (`validate-firmware` / dry-run).
- `firmware_copy_status: 0x00000000`.
- `firmware_plan_status: 0x00000000`.
- Modules: `1`.
- Blocks: `19`.
- Selected blocks: `19`.
- Copy enabled: `0`.
- Totals: IRAM `75152`, DRAM `159472`, DDR `465330`.
- Extents: IRAM end `0x0001290c`, DRAM end `0x00026f00`, DDR end `0x00080100`.
- Last parsed block: module `0`, block `18`, type `5`, offset `0x00080000`, size `256`.

Interpretation:

- The firmware parser and user-copy path survived the first post-hardening target test.
- The previous `checked_advance` page faults were not reproduced by the dry-run parser path on this build.
- Next hardware rung is `reset-only`; this is the first MMIO write rung and should be treated as materially riskier than validation.

## 2026-05-17 - `reset-only` rung survived

Command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    reset-only
```

Result:

- Helper accepted the request.
- Flags: `0x80000000` (`reset-only`).
- `firmware_copy_status: 0x00000000`.
- `firmware_plan_status: 0x00000000`.
- `shim_reset_status: 0x00000000`.
- SHIM CSR before reset: `0x0000790001e40001`.
- SHIM CSR with reset asserted: `0x0000790001e40007`.
- SHIM CSR after reset released: `0x0000790001e40006`.

Interpretation:

- The first MMIO write rung survived on build `2026-05-17-no-read-mmio-1`.
- Firmware parsing still succeeds before the reset operation.
- No firmware copy was attempted by this rung.
- Next rung should be map-only, starting with IRAM, so the mapping path is tested before any SRAM write loop is reintroduced.

## 2026-05-17 - `map-only-iram` rung survived

Command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    map-only-iram
```

Result:

- Helper accepted the request.
- Flags: `0x80800001` (`reset-first | map-only | IRAM`).
- `firmware_copy_status: 0x00000000`.
- `firmware_plan_status: 0x00000000`.
- `firmware_map_status: 0x00000000`.
- `firmware_plan: modules=1 blocks=19 selected=19 copy=13`.
- Last selected IRAM block: module `0`, block `15`, type `1`, offset `0x000006a0`, size `74348`.
- IRAM copy accounting in map-only mode: target `74348`, copied `74348`.
- Physical target: `0x00000000910d26a0`.
- Mapped physical page: `0x00000000910c0000`.
- Mapped virtual page: `0xffffffff97640000`.
- Mapped size: `77824`.
- Page offset: `1696`.
- Write pointer reported as `0x0000000000000000`, as expected for map-only.
- SHIM reset repeated successfully: before `0x0000790001e40006`, asserted `0x0000790001e40007`, released `0x0000790001e40006`.

Interpretation:

- IRAM destination calculation and MMIO mapping survived without writing firmware bytes.
- The map size covers the final IRAM block plus page alignment.
- The next equivalent safety check is `map-only-dram`.

## 2026-05-17 - `map-only-dram` rung survived

Command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    map-only-dram
```

Result:

- Helper accepted the request.
- Flags: `0x80800002` (`reset-first | map-only | DRAM`).
- `firmware_copy_status: 0x00000000`.
- `firmware_plan_status: 0x00000000`.
- `firmware_map_status: 0x00000000`.
- `firmware_plan: modules=1 blocks=19 selected=19 copy=2`.
- Last selected DRAM block: module `0`, block `17`, type `2`, offset `0x00007120`, size `130528`.
- DRAM copy accounting in map-only mode: target `130528`, copied `130528`.
- Physical target: `0x0000000091126120`.
- Mapped physical page: `0x0000000091107000`.
- Mapped virtual page: `0xffffffff97640000`.
- Mapped size: `131072`.
- Page offset: `288`.
- Write pointer reported as `0x0000000000000000`, as expected for map-only.
- SHIM reset repeated successfully: before `0x0000790001e40006`, asserted `0x0000790001e40007`, released `0x0000790001e40006`.

Interpretation:

- DRAM destination calculation and MMIO mapping survived without writing firmware bytes.
- The next equivalent safety check is `map-only-ddr` before any actual copy rung.

## 2026-05-17 - `map-only-ddr` refused safely

Command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    map-only-ddr
```

Result:

- Helper reported: `firmware write failed: Operation not allowed`.
- The target did not crash or hang.
- Flags: `0x80800004` (`reset-first | map-only | DDR`).
- `firmware_copy_status: 0x8000000f`.
- `firmware_plan_status: 0x00000000`.
- `firmware_map_status: 0x8000000d`.
- `firmware_plan: modules=1 blocks=19 selected=19 copy=3`.
- First attempted DDR-like block in this path: module `0`, block `1`, type `5`, offset `0x00001000`, size `103794`.
- Copy progress stayed at `copied=0`.
- SHIM reset still completed before the refusal.

Interpretation:

- The current safety gate refuses the DDR path cleanly instead of touching an unsupported mapping/copy path.
- Do not bypass this gate until the DDR/DCCM programming sequence is confirmed from reference source or documentation.
- Continue tiny write probes with IRAM/DRAM only, since their map-only rungs succeeded.

## 2026-05-17 - First actual IRAM write survived: block 15, 4 bytes

Command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-iram 15 4 0
```

Result:

- Helper accepted the request.
- Flags: `0x80000001` (`reset-first | IRAM`).
- Selected block: `15`.
- `firmware_copy_status: 0x00000000`.
- `firmware_plan_status: 0x00000000`.
- `firmware_map_status: 0x00000000`.
- `firmware_plan: modules=1 blocks=19 selected=1 copy=1`.
- Block: module `0`, block `15`, type `1`, offset `0x000006a0`, size `74348`.
- Byte offset: `0`.
- Byte limit: `4`.
- Target: `4`.
- Copied: `4`.
- Mapped physical page: `0x00000000910c0000`.
- Mapped virtual page: `0xffffffff8258e000`.
- Map size: `4096`.
- Page offset: `1696`.
- Write pointer: `0xffffffff8258e6a0`.
- IRAM copied total: `4`.
- IRAM extent: `0x000006a4`.

Interpretation:

- The first actual SRAM/MMIO firmware dword write survived.
- This is strong evidence that the previous `checked_advance` KDLs were from unsafe user-memory walking, not simply from writing one dword to the LPE firmware window.
- Next write ladder step is the same selected block with a 256-byte limit.

## 2026-05-17 - IRAM block 15, 256-byte write survived

Command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-iram 15 256 0
```

Result:

- Helper accepted the request.
- Selected block: `15`.
- Byte limit: `256`.
- `firmware_copy_status: 0x00000000`.
- `firmware_map_status: 0x00000000`.
- Target: `256`.
- Copied: `256`.
- Mapped physical page: `0x00000000910c0000`.
- Mapped virtual page: `0xffffffff825a7000`.
- Map size: `4096`.
- Page offset: `1696`.
- IRAM copied total: `256`.
- IRAM extent: `0x000007a0`.

Interpretation:

- The dword copy loop survived a larger but still single-page write.
- Next write step is `4096` bytes on the same block, which crosses the initial page boundary because the destination offset begins `1696` bytes into the mapped page.

## 2026-05-17 - IRAM block 15, 4096-byte cross-page write survived

Command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-iram 15 4096 0
```

Result:

- Helper accepted the request.
- Selected block: `15`.
- Byte limit: `4096`.
- `firmware_copy_status: 0x00000000`.
- `firmware_map_status: 0x00000000`.
- Target: `4096`.
- Copied: `4096`.
- Mapped physical page: `0x00000000910c0000`.
- Mapped virtual page: `0xffffffff8258e000`.
- Map size: `8192`.
- Page offset: `1696`.
- IRAM copied total: `4096`.
- IRAM extent: `0x000016a0`.

Interpretation:

- The firmware copy loop survived crossing the first mapped page boundary.
- This specifically lowers suspicion around page-rounded MMIO mapping and dword-loop bounds for IRAM.
- Next write ladder step is the full selected IRAM block 15, still not all IRAM blocks.

## 2026-05-17 - Full selected IRAM block 15 write survived

Command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-iram 15
```

Result:

- Helper accepted the request.
- Selected block: `15`.
- `firmware_copy_status: 0x00000000`.
- `firmware_map_status: 0x00000000`.
- Target: `74348`.
- Copied: `74348`.
- Mapped physical page: `0x00000000910c0000`.
- Mapped virtual page: `0xffffffff97640000`.
- Map size: `77824`.
- Page offset: `1696`.
- IRAM copied total: `74348`.
- IRAM extent: `0x0001290c`.

Interpretation:

- A full selected IRAM block copied successfully.
- The old crash signature is not reproduced by a long IRAM copy on the hardened build.
- Next write ladder step is a tiny DRAM write on known DRAM block `17`.

## 2026-05-17 - First actual DRAM write survived: block 17, 4 bytes

Command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-dram 17 4 0
```

Result:

- Helper accepted the request.
- Selected block: `17`.
- `firmware_copy_status: 0x00000000`.
- `firmware_plan_status: 0x00000000`.
- `firmware_map_status: 0x00000000`.
- Block: module `0`, block `17`, type `2`, offset `0x00007120`, size `130528`.
- Byte offset: `0`.
- Byte limit: `4`.
- Target: `4`.
- Copied: `4`.
- Mapped physical page: `0x0000000091107000`.
- Mapped virtual page: `0xffffffff825a7000`.
- Map size: `4096`.
- Page offset: `288`.
- Write pointer: `0xffffffff825a7120`.
- DRAM copied total: `4`.
- DRAM extent: `0x00007124`.

Interpretation:

- The first actual DRAM dword write survived.
- Next DRAM step is `4096` bytes on the same block, crossing a page boundary from the `288`-byte page offset.

## 2026-05-17 - DRAM block 17, 4096-byte cross-page write survived

Command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-dram 17 4096 0
```

Result:

- Helper accepted the request.
- Selected block: `17`.
- Byte limit: `4096`.
- `firmware_copy_status: 0x00000000`.
- `firmware_map_status: 0x00000000`.
- Target: `4096`.
- Copied: `4096`.
- Mapped physical page: `0x0000000091107000`.
- Mapped virtual page: `0xffffffff8258e000`.
- Map size: `8192`.
- Page offset: `288`.
- DRAM copied total: `4096`.
- DRAM extent: `0x00008120`.

Interpretation:

- The DRAM copy loop survived crossing a page boundary.
- Next write ladder step is the full selected DRAM block 17.

## 2026-05-17 - Full selected DRAM block 17 caused disconnect / likely crash

Command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-dram 17
```

Observed result:

- The command was sent after successful DRAM 4-byte and 4096-byte write rungs.
- No `firmware copy request accepted` line was returned for the full block command.
- The telnet session aborted with: `FATAL ERROR: Network error: Software caused connection abort`.
- Follow-up pings to `192.168.250.3` failed.

Interpretation:

- The first reproduced bad rung on build `2026-05-17-no-read-mmio-1` is full selected DRAM block 17.
- Known safe rungs immediately before this failure:
  - validate-firmware
  - reset-only
  - map-only-iram
  - map-only-dram
  - IRAM block 15 writes: 4 bytes, 256 bytes, 4096 bytes, full block
  - DRAM block 17 writes: 4 bytes, 4096 bytes
- The next source investigation should focus on large DRAM block copy behavior, mapping size, cache/ordering expectations, or whether writing the whole DRAM block before other prerequisite blocks destabilizes the LPE/SST state.

## 2026-05-17 - Local safety patch after DRAM full-block failure

Patch:

- Updated build tag to `2026-05-17-dram-4k-gate-1`.
- Added `TERRA_SST_DRAM_SAFE_WRITE_WINDOW_BYTES` with a current limit of `4096` bytes.
- Added a DRAM copy guard in `copy_firmware_block()`:
  - If block type is DRAM and the rounded MMIO access size is greater than `4096`, return `B_NOT_ALLOWED`.
  - This mirrors the existing conservative DDR write-window strategy.

Rationale:

- DRAM block 17 survived `4` bytes.
- DRAM block 17 survived `4096` bytes.
- DRAM block 17 full-block copy, `130528` bytes, dropped the target connection and follow-up pings failed.
- Until the actual failing boundary is isolated, large DRAM writes should fail safely instead of risking another KDL or hard lock.

Local validation:

- MSYS2 UCRT GCC 16.1 strict syntax pass: `TERRASOUND_GCC_STUB_STATUS=0`.
- MSYS2 UCRT GCC 16.1 analyzer pass: `TERRASOUND_GCC_ANALYZER_STATUS=0`.

MSYS2 note:

- Running `C:\msys64\ucrt64\bin\g++.exe` directly from PowerShell can exit with status `1` and no diagnostics if the MSYS2 DLL directories are not on `PATH`.
- Prepend `C:\msys64\ucrt64\bin;C:\msys64\usr\bin;` before local strict builds.

## 2026-05-17 - Target build/install of DRAM 4 KiB gate

Target build:

- Uploaded patched `TerraSound.cpp` to `/boot/home/terra_sound_build/TerraSound.cpp`.
- Built on Haiku with strict GCC warnings as errors.
- Linked with `/boot/system/develop/lib/_KERNEL_`.
- Installed to `/boot/home/config/non-packaged/add-ons/kernel/drivers/bin/terra_sound`.
- Backed up previous active binary outside the driver scan directory as `/boot/home/terra_sound_build/backups/terra_sound.no-read-mmio-1-before-dram-gate`.

Installed binary checks:

- Build tag found: `2026-05-17-dram-4k-gate-1`.
- `_KERNEL_` dependency found by `objdump -p`.

Next required action:

- Reboot before testing the new guard, because the old module may already be loaded in this boot.

## 2026-05-17 - DRAM full-block command now fails safely

Build under test:

- `2026-05-17-dram-4k-gate-1`.

Command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-dram 17
```

Result:

- Helper reported: `firmware write failed: Operation not allowed`.
- Host stayed reachable.
- Report read completed after the refusal.
- `firmware_copy_status: 0x8000000f`.
- `firmware_copy_flags: 0x80000002`.
- `firmware_copy_selected_block: 17`.
- `firmware_plan_status: 0x00000000`.
- `firmware_plan: modules=1 blocks=19 selected=1 copy=1`.
- Last block: module `0`, block `17`, type `2`, offset `0x00007120`, size `130528`.
- Copy progress: byte offset `0`, byte limit `4294967295`, target `130528`, copied `0`.
- Map status remained `0x8000000d`; no mapping was created.
- Reset still completed before refusal.

Interpretation:

- The new DRAM 4 KiB gate converts the previously crashing full-block command into a recoverable error.
- This confirms the guard is active on target.
- Next debugging strategy is to test DRAM block 17 in 4096-byte windows by varying `byteOffset`, not by raising the gate or retrying full-block writes.

## 2026-05-17 - DRAM block 17 fault window isolated

Build under test:

- `2026-05-17-dram-4k-gate-1`.

Chunk sweep command shape:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-dram 17 4096 BYTE_OFFSET
```

Observed sweep:

- `BYTE_OFFSET=4096`: survived.
- `BYTE_OFFSET=8192`: survived.
- `BYTE_OFFSET=12288`: command began, then telnet aborted before helper success/failure output.
- Follow-up pings failed.

Derived addresses:

- DRAM block 17 base firmware RAM offset: `0x00007120`.
- Safe window at byte offset `4096`: DRAM `0x00008120` through `0x0000911f`.
- Safe window at byte offset `8192`: DRAM `0x00009120` through `0x0000a11f`.
- Failing 4096-byte window begins at byte offset `12288`: DRAM `0x0000a120` through `0x0000b11f`.

Interpretation:

- The full-block crash is now narrowed to a 4 KiB DRAM access window beginning at DRAM offset `0x0000a120`.
- The crash is not simply caused by any DRAM write, not a page-boundary write in general, and not the first several DRAM pages.
- Next source change should add a DRAM fault-window guard for the known failing range before any further DRAM sweep.

## 2026-05-17 - Local guard for isolated DRAM fault window

Patch:

- Updated build tag to `2026-05-17-dram-a120-gate-1`.
- Added DRAM fault window:
  - Start: `0x0000a120`.
  - Size: `0x00001000`.
- Added `validate_dram_safe_access_range()`.
- `copy_firmware_block()` now rejects DRAM writes that overlap the known bad window before mapping or writing.

Rationale:

- DRAM block 17 byte offset `4096` survived.
- DRAM block 17 byte offset `8192` survived.
- DRAM block 17 byte offset `12288` dropped the target.
- The failing byte offset corresponds to DRAM offset `0x0000a120`.
- Guarding the known 4 KiB window should allow later DRAM pages to be tested without re-hitting the same crash.

Local validation:

- MSYS2 UCRT GCC 16.1 strict syntax pass: `TERRASOUND_GCC_STUB_STATUS=0`.
- MSYS2 UCRT GCC 16.1 analyzer pass: `TERRASOUND_GCC_ANALYZER_STATUS=0`.

## 2026-05-17 - Target build/install of DRAM `0x0000a120` fault-window gate

Target build:

- Uploaded patched `TerraSound.cpp` to `/boot/home/terra_sound_build/TerraSound.cpp`.
- Built on Haiku with strict GCC warnings as errors.
- Linked with `/boot/system/develop/lib/_KERNEL_`.
- Installed to `/boot/home/config/non-packaged/add-ons/kernel/drivers/bin/terra_sound`.
- Backed up previous active binary outside the driver scan directory as `/boot/home/terra_sound_build/backups/terra_sound.dram-4k-gate-before-a120`.

Installed binary checks:

- Build tag found: `2026-05-17-dram-a120-gate-1`.
- `_KERNEL_` dependency found by `objdump -p`.

Next required action:

- Reboot before testing the known fault-window guard.

## 2026-05-17 - Second DRAM block 17 fault window isolated

Build under test:

- `2026-05-17-dram-a120-gate-1`.

Observed sweep after guarding `0x0000a120`:

- `BYTE_OFFSET=16384`: survived.
- `BYTE_OFFSET=20480`: survived.
- `BYTE_OFFSET=24576`: survived.
- `BYTE_OFFSET=28672`: survived.
- `BYTE_OFFSET=32768`: survived.
- `BYTE_OFFSET=36864`: survived.
- `BYTE_OFFSET=40960`: survived.
- `BYTE_OFFSET=45056`: survived.
- `BYTE_OFFSET=49152`: survived.
- `BYTE_OFFSET=53248`: survived.
- `BYTE_OFFSET=57344`: survived.
- `BYTE_OFFSET=61440`: command began, then telnet aborted before helper success/failure output.
- Follow-up pings failed.

Derived addresses:

- DRAM block 17 base firmware RAM offset: `0x00007120`.
- Failing byte offset: `61440` / `0x0000f000`.
- Failing 4096-byte window begins at DRAM offset `0x00016120` and ends before `0x00017120`.

Interpretation:

- DRAM block 17 contains at least two crash-class 4 KiB windows:
  - `0x0000a120` through `0x0000b11f`.
  - `0x00016120` through `0x0001711f`.
- Both were found by single-window writes with reset-first and no DSP start.
- Next source change should add a second DRAM fault-window guard before testing later DRAM pages.

## 2026-05-17 - Local guard for second DRAM fault window

Patch:

- Updated build tag to `2026-05-17-dram-16120-gate-1`.
- Added second DRAM fault window:
  - Start: `0x00016120`.
  - Size: `0x00001000`.
- `kDramFaultWindows` now rejects both known DRAM crash-class windows:
  - `0x0000a120` through `0x0000b11f`.
  - `0x00016120` through `0x0001711f`.

Local validation:

- MSYS2 UCRT GCC 16.1 strict syntax pass: `TERRASOUND_GCC_STUB_STATUS=0`.
- MSYS2 UCRT GCC 16.1 analyzer pass: `TERRASOUND_GCC_ANALYZER_STATUS=0`.

## 2026-05-17 - Local conservative DRAM stride guard

Patch:

- Updated build tag to `2026-05-17-dram-stride-gate-1`.
- Kept confirmed DRAM fault windows:
  - `0x0000a120` through `0x0000b11f`.
  - `0x00016120` through `0x0001711f`.
- Added a predicted third DRAM guard from the observed `0x0000c000` stride:
  - `0x00022120` through `0x0002311f`.

Rationale:

- The first two confirmed fault windows are exactly `0x0000c000` apart.
- The predicted third start, `0x00022120`, is still inside DRAM block 17.
- Guarding it avoids knowingly steering the target into a repeated crash pattern before we understand why these DRAM windows fault.

Local validation:

- MSYS2 UCRT GCC 16.1 strict syntax pass: `TERRASOUND_GCC_STUB_STATUS=0`.
- MSYS2 UCRT GCC 16.1 analyzer pass: `TERRASOUND_GCC_ANALYZER_STATUS=0`.

## 2026-05-17 - Safe work while user away: stride guard installed and loaded

User note:

- The host was rebooted after the second DRAM fault-window panic.
- User is away from the machine, so avoid tests likely to crash or require physical intervention.

Actions taken:

- Uploaded local `2026-05-17-dram-stride-gate-1` source to `/boot/home/terra_sound_build/TerraSound.cpp`.
- Built on target with strict GCC warnings as errors.
- Linked with `/boot/system/develop/lib/_KERNEL_`.
- Installed to `/boot/home/config/non-packaged/add-ons/kernel/drivers/bin/terra_sound`.
- Backed up previous active binary as `/boot/home/terra_sound_build/backups/terra_sound.a120-before-stride-gate`.
- Confirmed installed binary tag with `strings`: `2026-05-17-dram-stride-gate-1`.
- Confirmed `_KERNEL_` dependency with `objdump -p`.
- Read `/dev/audio/terra_sound/0` using the safe report path; loaded report showed `driver_build_tag: 2026-05-17-dram-stride-gate-1`.
- Ran only `validate-firmware` afterward.

Safe validation result:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    validate-firmware
```

Result:

- Helper accepted the request.
- Firmware bytes: `701694`.
- Flags: `0x01000000`.
- No reset, mapping, or firmware write operation was requested.

Current loaded driver:

- `2026-05-17-dram-stride-gate-1`.

Safety boundary:

- No DRAM chunk sweep was continued while the user was away.
- Next risky work should wait until physical recovery is available.

## 2026-05-17 - Static firmware analysis result

Added host-side analyzer:

- `tools/host/analyze_sst_firmware.py`.

Generated firmware report:

- `docs/fw_sst_22a8_analysis.md`.

Key result:

- Firmware file: `third_party/linux_firmware/intel/fw_sst_22a8.bin`.
- SHA-256: `5f79292e95e16f3cd708dbab0317951d17728cdeadaf3317f05003bd115213ee`.
- SST header size: `32`.
- Firmware payload size: `701662`.
- Total file size: `701694`.
- Modules: `1`.
- Blocks: `19`.
- DRAM block 16 contains initialized data from `0x00000010` through `0x0000711f`.
- DRAM block 17 is entirely zero bytes from `0x00007120` through `0x00026eff`.
- Both confirmed DRAM crash windows are inside all-zero block 17:
  - `0x0000a120` through `0x0000b11f`.
  - `0x00016120` through `0x0001711f`.
- The predicted guarded window `0x00022120` through `0x0002311f` is also inside all-zero block 17.

Interpretation:

- The crashes are not caused by meaningful firmware bytes at those positions.
- The driver is writing zero-fill/BSS-like DRAM payload into unsafe LPE DRAM addresses.
- Full block 17 copying should remain disabled.
- Next safer source direction is to treat all-zero DRAM chunks as zero-fill metadata and either skip them or require a special explicit operation, while reporting skipped zero-fill separately from copied bytes.

## 2026-05-17 - Firmware binary deep dive

Generated raw byte-level report:

- `docs/fw_sst_22a8_binary_deep_dive.txt`.

Additional findings:

- The firmware contains three all-zero payload blocks:
  - Block 2: DDR, `0x0001a580`, size `361280`.
  - Block 17: DRAM, `0x00007120`, size `130528`.
  - Block 18: DDR, `0x00080000`, size `256`.
- DRAM block 16 contains initialized data and build timestamp strings:
  - `May 30 2016`.
  - `16:20:15`.
- DRAM block 17 immediately follows DRAM block 16 with no gap and is completely zero.
- All confirmed/predicted DRAM fault windows are literal zero bytes in the firmware file.
- The fault is therefore an address/window behavior, not a special data pattern.

Driver implication:

- Treat zero-fill separately from nonzero firmware writes.
- Do not blindly MMIO-copy all-zero BSS-like blocks into DRAM fault windows.
- Add counters/reporting for zero-fill skipped versus bytes actually written.
- Confirm Linux/ChromeOS behavior before relying on skipped zero-fill for real boot.

## 2026-05-17 - Zero-fill skip safety pivot

Question answered:

- Yes, the driver can stop using kernel panics as the boundary finder.
- The SST firmware's crash-class DRAM ranges are all-zero payload regions, so the normal copy path now treats all-zero DRAM/DDR windows as zero-fill metadata instead of writing them through MMIO.

Driver change:

- Build tag: `2026-05-17-zero-fill-skip-1`.
- Added zero-fill detection before firmware MMIO writes.
- All-zero DRAM/DDR windows are skipped by default.
- Skipped zero-fill is reported separately from copied firmware bytes.
- The report now records the last skipped zero-fill target type, target offset, size, and firmware-file offset.

Safety intent:

- A selected full DRAM block 17 copy should no longer walk into the known bad zero-fill windows.
- If zero-fill skipping is insufficient for DSP boot, that is now a later functional problem instead of a kernel-crash problem.
- Any future forced zero-write should be a separate explicit unsafe operation, not hidden inside the ordinary firmware-copy path.

## 2026-05-17 - Firmware limited disassembly pass

Added host-side extraction/report tool:

- `tools/host/disassemble_sst_firmware.py`.

Generated report and raw block views:

- `docs/fw_sst_22a8_disassembly_notes.md`.
- `build/firmware_disassembly/` contains extracted `.bin` files for all 19 firmware blocks.
- IRAM blocks also have `.24bit.txt` and `.32bit.txt` raw views.

Disassembly status:

- The firmware is a raw `$SST` container, not an ELF file.
- Local MSYS `objdump` supports x86/i386 only.
- The locally present Android LLVM objdump has ARM/AArch64/RISC-V/WebAssembly/x86, but no Xtensa target.
- A real opcode decode still needs an Xtensa/HiFi-compatible disassembler with the correct core configuration.

New binary findings:

- Main executable payload remains IRAM block 15:
  - RAM offset `0x000006a0`.
  - File offset `0x072272`.
  - Size `74348` bytes.
  - Entropy `7.177`, consistent with code-like data.
- Block 15 contains many aligned 32-bit words in DSP-view address ranges from `TerraSstRegisters.h`:
  - `iram_dsp`: 43 words.
  - `dram_dsp`: 174 words.
  - `ddr_dsp`: 132 words.
  - `lpe_sram`: 45 words.
- The first block 15 words include literal-looking references such as:
  - `0xff2c09bc` and `0xff2d1ce8`, matching DSP-view IRAM range.
  - `0xff307120`, `0xff304aa4`, `0xff304a58`, and other `0xff30xxxx` values, matching DSP-view DRAM range.
- Block 16 DRAM contains the visible build timestamp strings:
  - `May 30 2016`.
  - `16:20:15`.
- Blocks 2, 17, and 18 remain confirmed all-zero payloads.

Interpretation:

- The raw bytes do not give us trustworthy instruction mnemonics yet.
- The DSP-view address references are useful anyway: they confirm that IRAM code expects initialized DRAM/DDR layout and uses the `0xff2c0000`, `0xff300000`, and `0xc0000000` DSP address model already captured in our register header.
- This reinforces the current safety direction: copy nonzero IRAM and initialized DRAM, treat all-zero DRAM/DDR blocks as zero-fill metadata, and avoid writing those zero-fill windows through unsafe MMIO unless later evidence proves the DSP reset path leaves them dirty.

## 2026-05-17 - Firmware cross-reference pass

Added host-side cross-reference analyzer:

- `tools/host/analyze_sst_references.py`.

Generated report:

- `docs/fw_sst_22a8_reference_map.md`.

Method:

- Scans aligned 32-bit little-endian words only.
- Maps words into DSP-view firmware block ranges:
  - IRAM: `0xff2c0000` base.
  - DRAM: `0xff300000` base.
  - DDR: `0xc0000000` base.
- This is not instruction decoding, but it is useful for literal pools, tables, and data pointers.

New findings:

- Found `1407` aligned references into loaded firmware blocks.
- All three all-zero payload blocks are referenced somewhere:
  - Block 2 DDR zero-fill is referenced by blocks 1, 15, and 16.
  - Block 17 DRAM zero-fill is referenced by blocks 1, 15, and 16.
  - Block 18 DDR zero-fill is referenced by block 16.
- Cross-reference counts into zero-fill blocks:
  - Block 1 DDR -> block 2 DDR: `13`.
  - Block 1 DDR -> block 17 DRAM: `54`.
  - Block 15 IRAM -> block 2 DDR: `22`.
  - Block 15 IRAM -> block 17 DRAM: `71`.
  - Block 16 DRAM -> block 2 DDR: `25`.
  - Block 16 DRAM -> block 17 DRAM: `21`.
  - Block 16 DRAM -> block 18 DDR: `3`.
- References into known DRAM fault windows:
  - Confirmed window 1, `0x0000a120..0x0000b11f`: `27` aligned references.
  - Confirmed window 2, `0x00016120..0x0001711f`: `0` aligned references.
  - Predicted window 3, `0x00022120..0x0002311f`: `0` aligned references.

Interpretation:

- The all-zero blocks are almost certainly not disposable padding. They look like BSS/workspace regions referenced by code and initialized data.
- Skipping zero-fill writes is still the safest Haiku bring-up behavior because the bytes contain no information and the current write path faults on them.
- DSP boot correctness now depends on whether SST reset leaves these referenced zero-fill regions zeroed. If not, we need a safer zeroing mechanism, not a return to blind MMIO zero writes.

## 2026-05-17 - Zero-fill safe-prefix policy

User guidance:

- Fill inside the known-good data range, but stop exactly at the end.

Driver change:

- Build tag: `2026-05-17-zero-fill-safe-prefix-1`.
- Added `TERRA_SST_DRAM_ZERO_FILL_SAFE_END`, currently equal to the first confirmed DRAM fault-window start, `0x0000a120`.
- For all-zero DRAM windows, the loader may write only the prefix below `0x0000a120`.
- For DRAM block 17 selected from its start, this means:
  - write zero-fill from `0x00007120` through `0x0000a11f`.
  - stop before `0x0000a120`.
  - record the skipped tail starting at `0x0000a120`.
- DDR zero-fill remains skip-only because we do not yet have an equivalent known-good DDR zero-fill range.

Report change:

- `firmware_zero_fill` now reports:
  - total all-zero bytes encountered.
  - all-zero bytes actually written.
  - all-zero bytes skipped.
  - last skipped target type, target offset, size, and file offset.

Reasoning:

- The cross-reference pass showed that zero-fill block 17 is real workspace/BSS, so writing the known-safe prefix is useful.
- The first confirmed fault window also has references into it, so it may be real workspace too, but the current Haiku MMIO write path cannot safely touch it.
- This policy gives the DSP as much zeroed workspace as we have safely proven while preserving a clean software stop before the first known fault boundary.

## 2026-05-17 - Firmware-end write gate

User guidance:

- Gate writes to the end of the firmware.

Driver change:

- Build tag: `2026-05-17-firmware-end-gate-1`.
- Actual MMIO firmware writes now require the selected firmware window to be 32-bit aligned in size.
- The old final padded-dword behavior is disabled for the normal hardware path.
- The inner MMIO write loop now rechecks the source offset and payload size against the copied kernel-owned firmware image before every word write.

Reasoning:

- Linux-style padded final dword writes are reasonable once the loader is proven, but they can write target bytes beyond the exact firmware payload extent.
- During bring-up, every hardware write should correspond to bytes that exist inside the selected firmware window.
- If a future non-aligned payload tail matters, it should become an explicit, documented operation rather than an accidental overrun in the ordinary copy path.

## 2026-05-17 - Zero-fill safe-prefix target result

Target build installed and loaded:

- `2026-05-17-firmware-end-gate-1`.

Safe validation:

- `validate-firmware` returned success.
- Report showed `firmware_copy_status: 0x00000000` and `firmware_plan_status: 0x00000000`.

Former crash case retest:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-dram 17
```

Result:

- Request accepted.
- No KDL or hard lock.
- `firmware_copy_status: 0x00000000`.
- `firmware_copy_selected_block: 17`.
- `firmware_copy_progress: byte_offset=0 byte_limit=4294967295 target=12288 copied=12288`.
- `firmware_copy_totals: iram=0 dram=12288 ddr=0`.
- `firmware_copy_extents: iram_end=0x00000000 dram_end=0x0000a120 ddr_end=0x00000000`.
- `firmware_zero_fill: bytes=130528 written=12288 skipped=118240 last_type=2 last_offset=0x0000a120 last_size=118240 last_file_offset=583182`.

Interpretation:

- The loader now writes the known-good DRAM zero-fill prefix and stops exactly at the first confirmed fault boundary.
- This replaces the repeated block 17 KDLs with a recoverable, documented status path.
- The remaining one-page DRAM size gate is now too conservative for ranges entirely below `0x0000a120`; initialized DRAM block 16 still needs a safe path through that known-good region.

## 2026-05-17 - Initialized DRAM block 16 safe-prefix result

Driver change installed and loaded:

- Build tag: `2026-05-17-dram-prefix-gate-1`.
- The remaining one-page DRAM guard now allows larger DRAM writes when the entire access remains below `0x0000a120`.

Target validation:

- Loaded report confirmed `driver_build_tag: 2026-05-17-dram-prefix-gate-1`.
- `validate-firmware` returned success.

Initialized DRAM test:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-dram 16
```

Result:

- Request accepted.
- No KDL or hard lock.
- `firmware_copy_status: 0x00000000`.
- `firmware_copy_selected_block: 16`.
- `firmware_copy_last_block: module=0 block=16 type=2 offset=0x00000010 size=28944`.
- `firmware_copy_progress: byte_offset=0 byte_limit=4294967295 target=28944 copied=28944`.
- `firmware_copy_totals: iram=0 dram=28944 ddr=0`.
- `firmware_copy_extents: iram_end=0x00000000 dram_end=0x00007120 ddr_end=0x00000000`.
- `firmware_zero_fill: bytes=0 written=0 skipped=0 last_type=4294967295 last_offset=0xffffffff last_size=0 last_file_offset=0`.

Interpretation:

- The entire initialized DRAM block 16 can be copied safely as one operation.
- Combined with the block 17 safe-prefix result, the loader can now safely populate DRAM from `0x00000010` through `0x0000a11f` and stop exactly before the first confirmed fault page.

## 2026-05-17 - All-DRAM combined rung lost contact

Attempted next rung:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-dram
```

Context before attempt:

- Build loaded: `2026-05-17-dram-prefix-gate-1`.
- `copy-dram 16` survived as a full initialized DRAM copy.
- `copy-dram 17` survived by writing the known-good zero-fill prefix and stopping at `0x0000a120`.

Observed result:

- Telnet connection aborted during the `copy-dram` request before helper completion/report output was visible.
- Afterward, ping to `192.168.250.3` failed.
- Telnet port check timed out.

Interpretation:

- Treat this rung as failed until the machine is physically checked or comes back on the network.
- The important new boundary is sequencing, not address discovery:
  - block 16 alone is safe.
  - block 17 safe-prefix alone is safe.
  - block 16 followed by block 17 safe-prefix in one reset/copy request lost contact.
- Next code hardening should add a finer firmware-copy stop gate, such as a maximum number of copied blocks per request, or an explicit `copy-dram-prefix-plan` operation that can stop and report after each block without continuing automatically.

## 2026-05-17 - User-confirmed all-DRAM panic

User report:

- The `copy-dram` combined rung produced a kernel panic.
- The machine was manually rebooted.
- User conclusion: we cannot write to the bad blocks.

Decision:

- Broad copy paths must not write block 17 zero-fill, even the previously proven safe prefix.
- The safe-prefix write remains useful as an explicit selected-block diagnostic, but it should not be part of normal all-DRAM or full-firmware loading.
- The next target build should use `2026-05-17-explicit-zero-fill-1`, where broad zero-fill writes are skipped and reported.

## 2026-05-17 - Broad `copy-dram` remains unsafe

Attempted with target build:

- `2026-05-17-explicit-zero-fill-1`.

Expected policy:

- Copy initialized DRAM block 16.
- Skip zero-fill block 17 in broad mode.
- Report skipped zero-fill instead of writing it.

Observed result:

- Loaded report confirmed `2026-05-17-explicit-zero-fill-1`.
- `validate-firmware` succeeded.
- Running broad `copy-dram` again aborted telnet before helper completion.
- Ping and telnet checks failed afterward.

Interpretation:

- Broad DRAM-only sequencing is unsafe even when zero-fill block 17 is skipped.
- The crash is therefore not only "writing bad zero-fill bytes".
- Possible causes include DRAM-only partial load sequencing, DSP reset/release behavior, or hardware reacting to initialized DRAM without the matching IRAM load.
- `copy-dram 16` remains a known-good selected operation.
- `copy-dram 17` remains a known-good explicit diagnostic only when writing the safe prefix, but it should not be part of broad mode.

Next source policy:

- Forbid broad DRAM-only copy requests with `B_NOT_ALLOWED`.
- Keep selected DRAM block operations available for diagnosis.
- Continue toward an evidence-backed combined IRAM+DRAM path rather than using DRAM-only broad mode.

## 2026-05-17 - Broad DRAM-only gate

Driver change:

- Build tag: `2026-05-17-no-broad-dram-1`.
- Broad DRAM-only requests now return `B_NOT_ALLOWED` before touching hardware:
  - `copy-dram` with no selected block is forbidden.
- Selected DRAM requests remain available:
  - `copy-dram 16` for initialized DRAM block 16 diagnostics.
  - `copy-dram 17` for explicit zero-fill safe-prefix diagnostics.

Validation:

- Local strict GCC syntax pass: clean.
- Local GCC analyzer pass: clean.

Reasoning:

- The broad DRAM-only failure persisted even when zero-fill writes were skipped.
- The safe policy is to remove that broad operation entirely until we understand whether DRAM-only sequencing, reset release, or partial firmware state is the actual trigger.

## 2026-05-17 - `no-broad-dram` target result

Installed and loaded build:

- `2026-05-17-no-broad-dram-1`.

Validation:

- Loaded report confirmed `driver_build_tag: 2026-05-17-no-broad-dram-1`.
- `validate-firmware` succeeded.

Former panic command retest:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-dram
```

Result:

- Helper printed: `firmware write failed: Operation not allowed`.
- No KDL.
- No network drop.
- Report showed `firmware_copy_status: 0x8000000f`.

Interpretation:

- Broad DRAM-only copy is now successfully fenced off before hardware access.
- This turns the previously panicking command into a normal recoverable failure.
- Next progress should avoid DRAM-only sequencing and test IRAM plus safe DRAM behavior instead.

## 2026-05-17 - Broad `copy-iram` lost contact

Attempted on build:

- `2026-05-17-no-broad-dram-1`.

Command:

```sh
/boot/home/terra_sst_firmware_copy \
    /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /dev/audio/terra_sound/0 \
    copy-iram
```

Observed result:

- Telnet aborted before helper completion output.
- Ping failed afterward.
- Telnet port check timed out.

Interpretation:

- Broad-mode copying itself is unsafe, not only broad DRAM-only copying.
- Selected block 15 had survived previously, so the next useful strategy is selected-block laddering, not broad `copy-iram`.
- Source should fence all broad hardware copy requests unless they are dry-run or map-only.

## 2026-05-17 - Broad IRAM KDL confirmed and selected-copy-only source gate

User report:

- The broad `copy-iram` attempt produced a kernel panic.
- The machine is rebooting.

Driver change prepared locally:

- Build tag: `2026-05-17-selected-copy-only-1`.
- Any hardware copy request with firmware memory flags and no selected block now returns `B_NOT_ALLOWED`.
- Broad `dry-run` and `map-only` remain available.
- Selected block copy requests remain available for narrow probes.

Validation:

- Local strict GCC syntax pass: clean.
- Local GCC analyzer pass: clean.

Reasoning:

- Broad `copy-dram` and broad `copy-iram` both reached KDL-class failures.
- The testing interface must now be selected-block-only until the loader sequencing is much better understood.

## 2026-05-17 - Staged firmware-copy design

Prepared local build:

- Driver build tag: `2026-05-17-staged-copy-1`.
- Helper now supports staged no-reset selected-block modes:
  - `stage-iram` / `session-iram` / `copy-iram-session`.
  - `stage-dram` / `session-dram` / `copy-dram-session`.
  - `stage-ddr` / `session-ddr` / `copy-ddr-session`.

Safe loading model inferred from the crash log history:

1. Use `reset-only` once to establish a known SST reset state.
2. Use one selected-block staged copy per request.
3. Do not reset between staged copies.
4. Skip broad hardware-copy operations entirely.
5. Skip zero-fill blocks by default unless explicitly selected for a diagnostic safe-prefix probe.
6. Stop after each selected block and read the report before proceeding.

Driver safety rules:

- Staged copy requires a selected block.
- Staged copy refuses unless `sLastShimResetStatus == B_OK`.
- Staged copy cannot request start/IPCs/SSP/route/stream operations.
- Broad hardware copy with no selected block remains forbidden.

Validation:

- Local strict GCC syntax pass for driver: clean.
- Local GCC analyzer pass for driver: clean.
- Local strict GCC syntax pass for helper: clean.

Reasoning:

- Broad `copy-dram` and broad `copy-iram` both reached KDL-class failures.
- Selected block operations gave useful evidence and survived several known ranges.
- The safest path to a complete firmware image is therefore a reset-once, selected-block staged loader where every request has one exact target block and a recoverable report.

## 2026-05-17 - Staged-copy target proof

Installed and loaded build:

- `2026-05-17-staged-copy-1`.

Helper support installed:

- `stage-iram`.
- `stage-dram`.
- `stage-ddr`.

Proof ladder:

1. Initial report:
   - `driver_build_tag: 2026-05-17-staged-copy-1`.
   - `shim_reset_status: 0x8000000d`.
2. `stage-iram 15` before reset:
   - Failed normally with `Operation not allowed`.
3. `reset-only`:
   - Succeeded.
4. `stage-iram 15` after reset:
   - Succeeded.
   - Flags: `0x00400001`.
   - Selected block: `15`.
   - Copied `74348` bytes.
   - IRAM extent ended at `0x0001290c`.
   - No zero-fill involved.

Interpretation:

- The session gate works.
- The driver now supports the inferred safe loader shape: reset once, then copy one selected block per request without resetting again.
- Next target ladder should stage nonzero blocks in firmware order and stop/report after each block.

## 2026-05-17 - Staged DDR block 1 full-copy refused safely

Attempted:

```sh
reset-only
stage-ddr 1
```

Result:

- `reset-only` succeeded.
- `stage-ddr 1` returned `Operation not allowed`.
- No KDL or network drop.
- Report:
  - `firmware_copy_status: 0x8000000f`.
  - `firmware_copy_flags: 0x00400004`.
  - `firmware_copy_selected_block: 1`.
  - `firmware_copy_last_block: module=0 block=1 type=5 offset=0x00001000 size=103794`.
  - `firmware_copy_progress: byte_offset=0 byte_limit=4294967295 target=103794 copied=0`.

Interpretation:

- The staged gate is working, but DDR block 1 is still limited by the current 4096-byte DDR write window.
- Safe DDR staging should copy block 1 in selected chunks using `stage-ddr 1 4096 BYTE_OFFSET`.
- Block 1 ends before the currently known DDR fault windows, so the next risk is chunk sequencing, not a known bad DDR address.

## Staged DDR copy retry, build 2026-05-17-staged-copy-1

The target was retried after an apparent accidental power-button event.
The loaded driver reported `driver_build_tag: 2026-05-17-staged-copy-1`.

Safe result observed:

- `reset-only` returned success.
- `stage-ddr 1 4096 0` returned success.
- Report after the write showed `firmware_copy_status: 0x00000000`.
- Report after the write showed `firmware_copy_progress: byte_offset=0 byte_limit=4096 target=4096 copied=4096`.
- Report after the write showed `firmware_copy_totals: iram=0 dram=0 ddr=4096`.
- Report after the write showed `firmware_copy_extents: iram_end=0x00000000 dram_end=0x00000000 ddr_end=0x00002000`.

Inconclusive or unsafe result:

- A follow-up batch beginning with `stage-ddr 1 4096 4096` did not return useful console output before the local plink timeout.
- Immediately after that timeout, TCP port 23 and ping to `192.168.250.3` were unreachable from the Windows host.
- Treat DDR block 1 offset `0x1000` as the next suspect until retested alone after reboot.
- Do not run multi-command DDR staging batches until offset `0x1000` is isolated.

## 2026-05-17 - DDR page-0 gate after staged-copy panic

The user confirmed the unreachable target was a full kernel panic after the
batch that began with:

```sh
stage-ddr 1 4096 4096
```

Known-good DDR evidence remains limited to:

- Firmware block: module `0`, block `1`, type `5`.
- Block RAM offset: `0x00001000`.
- Request: `stage-ddr 1 4096 0`.
- Copied range: DDR `0x00001000..0x00001fff`.
- Reported end: `ddr_end=0x00002000`.

The first unreported request would have started at block byte offset
`0x00001000`, which maps to DDR RAM offset `0x00002000`. That is now treated
as unsafe until proven otherwise.

Driver change:

- Build tag advanced to `2026-05-17-ddr-page0-gate-1`.
- DDR writes are refused unless the whole access is contained below
  `TERRA_SST_DDR_PROVEN_WRITE_END == 0x00002000`.
- This intentionally prevents firmware boot for now, but it should stop the
  repeated DDR page-fault loop while we investigate whether Linux is relying on
  additional DDR/IMR ownership setup that Haiku has not reproduced yet.

## 2026-05-17 - DDR page-0 gate target proof

Installed and loaded build:

- `2026-05-17-ddr-page0-gate-1`.

Target build/install validation:

- Driver rebuilt on Haiku with strict warnings and `-Werror`.
- Helper rebuilt on Haiku with strict warnings and `-Werror` because the installed
  helper initially did not recognize `stage-ddr`.
- New driver build tag confirmed through `/dev/audio/terra_sound/0`.

Test ladder:

1. `reset-only`
   - Accepted.
   - `shim_reset_status: 0x00000000`.
2. `stage-ddr 1 4096 0`
   - Accepted.
   - `firmware_copy_status: 0x00000000`.
   - `firmware_copy_progress: byte_offset=0 byte_limit=4096 target=4096 copied=4096`.
   - `firmware_copy_totals: iram=0 dram=0 ddr=4096`.
   - `firmware_copy_extents: iram_end=0x00000000 dram_end=0x00000000 ddr_end=0x00002000`.
3. `stage-ddr 1 4096 4096`
   - Refused safely by the driver.
   - Helper reported `firmware write failed: Operation not allowed`.
   - Report after refusal showed `firmware_copy_status: 0x8000000f`.
   - Report after refusal showed `firmware_copy_progress: byte_offset=4096 byte_limit=4096 target=4096 copied=0`.
   - No KDL, no network drop.

Interpretation:

- The driver now converts the previously crashing DDR offset into a normal
  `B_NOT_ALLOWED` failure.
- Current evidence says direct writes through `0x20000000 + DDR ramOffset` are
  only proven for DDR RAM range `0x00001000..0x00001fff`.
- The next correctness question is not chunk size. It is whether Haiku has the
  same DDR/IMR ownership and mapping state that Linux has before Linux copies
  the SST DDR firmware blocks.

## 2026-05-17 - DDR block-staged gate

The previous `ddr-page0-gate-1` build successfully converted the staged
`stage-ddr 1 4096 4096` crash into `Operation not allowed`, but the older notes
show a stronger fact: `copy-ddr 1 103792 0` survived on the block-stable mapping
build.

Revised interpretation:

- DDR block 1 bytes are not inherently unsafe up to the known aligned prefix.
- The unsafe pattern is splitting block 1 into separate staged requests with a
  nonzero `byte_offset`.
- The safer loader shape is selected whole-prefix block copy, not page-by-page
  DDR staging.

Driver change:

- Build tag advanced to `2026-05-17-ddr-block-staged-1`.
- DDR writes now require a known-good range shape:
  - block 1 at DDR offset `0x00001000`, starting byte offset `0`, up to
    `103792` aligned bytes.
  - block 18 at DDR offset `0x00080000`, starting byte offset `0`, up to
    `256` bytes.
- DDR writes with nonzero request byte offsets are refused.
- This keeps the staged second-page crash fenced while reopening the older
  block-stable path that previously copied block 1 successfully.

## 2026-05-17 - Session-staged DDR prefix is unsafe

On build `2026-05-17-ddr-block-staged-1`, the target was rebooted and the
loaded build tag was confirmed. The next test used separate requests:

```sh
reset-only
stage-ddr 1 65536 0
```

Result:

- `reset-only` returned success.
- The `stage-ddr 1 65536 0` request did not return a helper success line.
- A follow-up reachability check showed telnet and ping unreachable.

Important interpretation:

- Older notes show `copy-ddr 1 65536 0` and even `copy-ddr 1 103792 0`
  surviving when reset and copy happened in the same kernel write request.
- The unsafe variable is therefore not just the DDR byte range. It is the
  split-session access shape: reset in one syscall, then DDR copy in another
  syscall.
- The next loader shape should be a single explicit request that resets once
  and copies known-safe firmware blocks in firmware order. Do not continue the
  reset-only plus stage-ddr experiment.

## 2026-05-17 - Full safe-image still crashes

Build tested:

- `2026-05-17-safe-image-1`.

Attempted operation:

```sh
terra_sst_firmware_copy ... safe-image
```

Observed:

- Read-only report before the operation confirmed build tag
  `2026-05-17-safe-image-1`.
- The helper did not return its success line.
- The follow-up report command did not produce output.
- Ping and telnet were unreachable afterward.

Interpretation:

- A single reset-and-copy request is necessary, but not sufficient.
- The crash could be block 1 again, or it could be a later block in the
  full safe-image order. Because there was no report after the request, the
  next tool needs an explicit stop-after-block diagnostic so we can keep the
  reset-and-copy shape while narrowing the block boundary.

## 2026-05-17 - Safe-image stop-after-block diagnostic

Prepared next build:

- `2026-05-17-safe-image-stop-1`.

Purpose:

- Keep the important shape from Linux and the older working Haiku attempts:
  reset and copy happen inside one kernel write request.
- Add a diagnostic stop boundary so the request can copy firmware-table blocks
  only through a chosen block index.

Helper usage:

```sh
terra_sst_firmware_copy ... safe-image-through 1
terra_sst_firmware_copy ... safe-image-through 2
terra_sst_firmware_copy ... safe-image-through 3
```

Semantics:

- With `safe-image` and no block argument, `selected_block` remains
  `0xffffffff` and the driver attempts the whole safe image.
- With `safe-image-through N`, `selected_block` is interpreted as a maximum
  firmware block index, not as an exact selected block.
- Zero-fill blocks remain skipped in safe-image mode.
- DDR byte offsets remain forbidden; the copy begins at each block's firmware
  RAM offset and uses the block-stable mapping path.

## 2026-05-17 - safe-image-through 1 panic

Build tested:

- `2026-05-17-safe-image-stop-2`.

Attempted operation:

```sh
terra_sst_firmware_copy ... safe-image-through 1
```

Observed:

- Read-only report before the operation confirmed the build tag.
- The helper did not return its success line.
- The user reported a kernel panic and rebooted the host.

Interpretation:

- `safe-image-through 1` should only reach block 0 custom info and block 1 DDR.
- Block 0 is not copied by `should_copy_firmware_block()`.
- Therefore this panic is associated with the new safe-image flag shape while
  copying DDR block 1, before any IRAM or DRAM firmware blocks are involved.
- Older notes show that the exact selected operation `copy-ddr 1 103792 0`
  survived on the block-stable mapping build.

Next test:

```sh
terra_sst_firmware_copy ... copy-ddr 1 103792 0
```

This deliberately returns to the older selected-block reset-and-copy path and
avoids the `SAFE_IMAGE | ALL` flag mix.

## 2026-05-17 - selected copy-ddr 1 103792 now panics

Build tested:

- `2026-05-17-safe-image-stop-2`.

Attempted operation:

```sh
terra_sst_firmware_copy ... copy-ddr 1 103792 0
```

Observed:

- Read-only report before the operation confirmed the build tag.
- The helper did not return its success line.
- The user reported a kernel panic and rebooted the host.

Why this matters:

- This is the exact older selected DDR block shape that survived under
  `2026-05-17-block-map-1`.
- The failure is therefore no longer explained by only the `SAFE_IMAGE | ALL`
  flag mix.
- The next comparison should use the smallest previously safe selected block 1
  prefix, `copy-ddr 1 4096 0`. If that fails, the regression is in reset/map/write
  mechanics before cumulative DDR size matters.

## 2026-05-17 - selected copy-ddr 1 small prefix still survives

Build tested:

- `2026-05-17-safe-image-stop-2`.

Operation:

```sh
terra_sst_firmware_copy ... copy-ddr 1 4096 0
```

Result:

- Helper returned success.
- Driver report:
  - `firmware_copy_status: 0x00000000`.
  - `firmware_copy_flags: 0x80000004`.
  - `firmware_copy_selected_block: 1`.
  - `firmware_copy_progress: byte_offset=0 byte_limit=4096 target=4096 copied=4096`.
  - `firmware_copy_physical: 0x0000000020002000`.
  - `firmware_map_status: 0x00000000`.
  - `firmware_map: phys=0x0000000020001000 size=4096 page_offset=0`.
  - `firmware_copy_totals: iram=0 dram=0 ddr=4096`.
  - `firmware_copy_extents: ddr_end=0x00002000`.

Interpretation:

- The current driver can still perform a selected reset-first DDR block 1 write.
- The `copy-ddr 1 103792 0` panic is therefore size/boundary dependent again,
  not an immediate failure of reset, mapping, or the selected-copy mode.

## 2026-05-17 - selected copy-ddr 1 65536 panics in current build

Build tested:

- `2026-05-17-safe-image-stop-2`.

Operation:

```sh
terra_sst_firmware_copy ... copy-ddr 1 65536 0
```

Observed:

- The helper did not return its success line.
- The user reported a kernel panic and rebooted the host.

Current boundary:

- `copy-ddr 1 4096 0` survives.
- `copy-ddr 1 65536 0` panics.

Comparison with older notes:

- On `2026-05-17-block-map-1`, `copy-ddr 1 65536 0` survived.
- The current selected-copy path still has DDR-specific 32-byte chunks and a
  1 ms sleep while the block mapping is held. The next change should remove
  that DDR-specific paced loop and return selected DDR block copying to the
  normal 4096-byte chunk cadence, closer to the old block-map/Linux memcpy32
  behavior.

## 2026-05-17 - DDR unpaced block-copy build prepared

Build tag prepared:

- `2026-05-17-ddr-unpaced-block-1`.

Change:

- DDR selected-copy chunks now use the normal firmware copy chunk size:
  `TERRA_SST_COPY_CHUNK_BYTES == 4096`.
- DDR copy pause is disabled:
  `TERRA_SST_DDR_COPY_PAUSE_US == 0`.

Reason:

- The current build still survives a 4096-byte DDR block 1 prefix but panics at
  65536 bytes.
- The older block-map ladder survived the same 65536-byte prefix and later much
  larger prefixes.
- The strongest code-shape difference still visible in the current path is the
  DDR-specific 32-byte paced loop, which keeps the block mapping active while
  sleeping thousands of times. Linux's `__iowrite32_copy()` does not do that.

## 2026-05-17 - DDR unpaced 65536 still panics

Build tested:

- `2026-05-17-ddr-unpaced-block-1`.

Operation:

```sh
terra_sst_firmware_copy ... copy-ddr 1 65536 0
```

Observed:

- Read-only report before the operation confirmed the build tag.
- The helper did not return a success line.
- Follow-up ping and telnet were unreachable.
- The user confirmed a kernel panic.

Interpretation:

- Removing the DDR 32-byte paced loop was not sufficient.
- Current code still differs materially from Linux's loader. Stop tweaking DDR
  chunk sizes and compare the actual Linux load sequence against our current
  sequence before the next target write.

## 2026-05-18 - Linux-shaped load path prepared

Decision:

- Treat the Linux SST driver as the authoritative loader shape.
- Stop treating selected DDR prefix experiments as the main path to audio.

Linux reference behavior:

- `sst_acpi.c` maps IRAM, DRAM, SHIM, mailbox, and DDR resources once during
  ACPI probe with `devm_ioremap()`.
- `sst_load_fw()` requires `SST_RESET`, prevents deep C-states, resets the DSP,
  copies the parsed firmware memcpy list, writes DCCM DDR configuration, starts
  the DSP, then waits for firmware download acknowledgement.
- Firmware memory copies use `memcpy32_toio()` / `__iowrite32_copy()`.

Local source change:

- Build tag advanced to `2026-05-18-linux-shaped-load-1`.
- Added explicit `TERRA_SST_COPY_FLAG_LINUX_LOAD`.
- Added persistent explicit-operation mappings for SST IRAM, DRAM, and DDR:
  - `terra_sst_iram_resource`
  - `terra_sst_dram_resource`
  - `terra_sst_ddr_resource`
- `linux-copy` helper mode now requests reset plus firmware copy through those
  persistent mappings.
- `linux-load` helper mode requests reset plus firmware copy plus DCCM config
  and DSP start through the same path.

Haiku safety exception:

- All-zero DRAM/DDR firmware blocks are still treated as zero-fill metadata and
  skipped by the hardware write path for now.
- This differs from Linux, but follows the crash evidence. If DSP boot requires
  these regions to be explicitly zeroed, the next fix should be a safe zeroing
  mechanism for the persistent mappings, not a return to blind selected DDR
  probes.

Local validation:

- Strict local driver syntax build: clean.
- Strict local helper syntax build: clean.

Sources:

- Linux SST ACPI resource mapping:
  `https://codebrowser.dev/linux/linux/sound/soc/intel/atom/sst/sst_acpi.c.html`
- Linux SST firmware load sequence:
  `https://codebrowser.dev/linux/linux/sound/soc/intel/atom/sst/sst_loader.c.html`

## 2026-05-18 - linux-copy still panics

Build tested:

- `2026-05-18-linux-shaped-load-1`.

Operation:

```sh
terra_sst_firmware_copy ... linux-copy
```

Observed:

- Read-only report before the operation confirmed the build tag.
- The helper did not return a success line.
- Follow-up ping and telnet were unreachable.

Interpretation:

- Persistent explicit-operation IRAM/DRAM/DDR mappings were not sufficient by
  themselves.
- The remaining structural Linux differences are now the important suspects:
  - Terra still does not attach to and own the `808622A8` LPE ACPI device.
  - Terra does not parse ACPI resources through Haiku's device-manager resource
    ownership path.
  - Terra does not prevent deep CPU C-states during the firmware-copy window.
  - Terra does not maintain an SST state object equivalent to Linux's
    `SST_RESET -> SST_FW_LOADING -> SST_FW_RUNNING` state machine.
  - Terra skips all-zero BSS blocks for safety, while Linux's memcpy list writes
    every firmware block.

Linux reference details checked:

- `sst_acpi.c` maps IRAM, DRAM, SHIM, mailbox, and DDR from ACPI resources with
  `devm_ioremap()` during probe.
- `sst_parse_module_memcpy()` adds each non-custom block to a memcpy list as
  `ctx->{iram,dram,ddr} + block->ram_offset`.
- `sst_do_memcpy()` copies that list with `memcpy32_toio()`.
- `sst_load_fw()` creates a firmware-download wait block, prevents C-states
  beyond C6, sets state to `SST_FW_LOADING`, resets, copies, writes DCCM config,
  starts, waits for the firmware download acknowledgement, then restores CPU
  latency QoS.

## 2026-05-18 - Recenter linux-copy on proven Linux semantics

The `linux-copy` failure showed that the previous build had overloaded the
word "Linux". It changed the Haiku driver to persistently map IRAM, DRAM, and
DDR, because Linux keeps stable `__iomem` mappings. That is only half of the
Linux truth.

The missing half is resource ownership:

- Linux maps those ranges while attached to the `808622A8` LPE ACPI device.
- The Terra Haiku driver still publishes primarily from the codec-side bring-up
  path and uses explicit legacy writes for experiments.
- A persistent raw mapping from this diagnostic path is therefore not the same
  architectural state as Linux's ACPI-probed SST context.

The older successful loader path is the better lodestone for the immediate
Haiku implementation because it already matched the Linux firmware semantics
that matter for the DSP:

- reset and copy happen in the same request
- firmware blocks are copied in firmware-table order
- writes are explicit 32-bit MMIO stores, matching Linux's `__iowrite32_copy()`
- DCCM receives the physical DDR resource base, `0x20000000`
- DSP start produced firmware init IPC after those rules were in place

Local source change:

- Build tag advanced to `2026-05-18-linux-reference-load-1`.
- `linux-copy`, `linux-reference-copy`, `linux-load`, and
- In linux-load mode, Terra-specific zero-fill elision and fault-window
  chopping are bypassed.
- The code comments now explicitly distinguish Linux firmware semantics from
  Linux ACPI resource ownership.

Next target step, once built and installed:

```sh
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  linux-reference-copy
```

If that still panics, the next architectural move should not be another DDR
chunk experiment. It should be making the driver attach to the `808622A8` LPEA
ACPI node so Haiku's resource ownership model is closer to Linux's
`sst_acpi.c`.

## 2026-05-18 - linux-reference-copy padded-tail panic

Build tested:

- `2026-05-18-linux-reference-load-1`.

Operation:

```sh
terra_sst_firmware_copy ... linux-reference-copy
```

Observed:

- Read-only report before the operation confirmed the build tag.
- The helper did not return a success line.
- The user reported a kernel panic.
- The visible KDL stack included:
  - `read_uint32_le_padded`
  - `copy_firmware_block`
  - `copy_sst_firmware_image`
  - `legacy_write`
  - `common_user_io`

Interpretation:

- This panic is different from a direct target-MMIO fault. It faulted while
  forming a source dword for the firmware copy.
- The previous local interpretation of Linux's `memcpy32_toio()` was wrong.
  Linux does not synthesize a padded final dword for odd-sized firmware
  blocks.
- Current Linux `sst_loader.c` defines `memcpy32_toio(dst, src, count)` as
  `__iowrite32_copy(dst, src, count / 4)`. The odd tail is therefore truncated
  to complete 32-bit words.

Local source change:

- Build tag advanced to `2026-05-18-linux-word-count-1`.
- `linux-copy` / `linux-reference-copy` now copy only complete 32-bit firmware
  words, matching Linux's `count / 4` rule.
- Linux-reference reporting now counts only the bytes that are actually written
  by that word-count rule. For this firmware, DDR block 1 writes `103792`
  bytes from its `103794` byte payload.

Source:

- Linux SST loader:
  `https://codebrowser.dev/linux/linux/sound/soc/intel/atom/sst/sst_loader.c.html`

## 2026-05-18 - linux-reference-copy succeeds with Linux word count

Build tested:

- `2026-05-18-linux-word-count-1`.

Operation:

```sh
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  linux-reference-copy
```

Result:

```text
firmware copy request accepted: 701694 firmware bytes, flags=0x80100007
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80100007
firmware_copy_last_block: module=0 block=18 type=5 offset=0x00080000 size=256
firmware_copy_progress: byte_offset=0 byte_limit=4294967295 target=256 copied=256
firmware_copy_physical: 0x0000000020080100
firmware_map_status: 0x00000000
shim_reset_status: 0x00000000
firmware_copy_totals: iram=75152 dram=159472 ddr=465328
firmware_copy_extents: iram_end=0x0001290c dram_end=0x00026f00 ddr_end=0x00080100
firmware_zero_fill: bytes=0 written=0 skipped=0
```

Interpretation:

- The panic in `2026-05-18-linux-reference-load-1` was caused by our invented
  padded-tail source read, not by the Linux word-copy path.
- DDR total is now `465328`, not the firmware payload total `465330`, because
  Linux copies complete 32-bit words only.
- The full firmware copy is back to a known-good state, now for a better
  reason: it matches Linux's `memcpy32_toio()` word-count semantics.

Next rung:

```sh
terra_sst_firmware_copy ... linux-reference-load
```

This should perform the same corrected firmware copy, write DCCM with physical
DDR base `0x20000000`, start the DSP, and wait for the firmware init IPC.

## 2026-05-18 - linux-reference-load succeeds

Build tested:

- `2026-05-18-linux-word-count-1`.

Operation:

```sh
terra_sst_firmware_copy ... linux-reference-load
```

Result:

```text
firmware copy request accepted: 701694 firmware bytes, flags=0xc0100007
firmware_copy_status: 0x00000000
firmware_copy_flags: 0xc0100007
dccm_config_status: 0x00000000
dccm_config: ddr_base=0x20000000 feature=0x00000001
shim_start_status: 0x00000000
shim_start_csr: before=0x0000790001e40006 asserted=0x0000790001e40007 started=0x0000790001e4080a
shim_start_imrx: before=0x0000000000000000 configured=0x00000000ffff003a
shim_start_ipc: ipcx=0x0000000000000000 ipcd=0xa000030100000026 isrx=0x0000000000000002 isrd=0x0000000000000000 polls=1
mbox_recv_status: 0x00000000
mbox_recv_words: 00000000 00000001 010b0202 2079614d 32203033 00363130 00000000 323a3631
ipc_ack_status: 0x00000000
ipc_ack: isrx=0x0000000000000002 ipcd=0x6000030100000000 imrx=0x00000000ffff003a
ipc_post_ack: isrx=0x0000000000000000 ipcd=0x2000030100000000
firmware_copy_totals: iram=75152 dram=159472 ddr=465328
```

Interpretation:

- The corrected Linux word-count loader is now proven through firmware boot.
- The firmware init mailbox payload matches the earlier successful bring-up.
- The next step should keep the `TERRA_SST_COPY_FLAG_LINUX_LOAD` path and add
  one operation at a time on top of it. Do not use the older broad
  `all+start+...` modes for new testing, because they do not select the
  corrected Linux copy semantics.

Next source change:

- Add `linux-reference-ssp`, meaning corrected Linux firmware load plus only
  `SBA_HW_SET_SSP`.

## 2026-05-18 - linux-reference-ssp first gate refused safely

Build tested:

- `2026-05-18-linux-ssp-1`.

Operation:

```sh
terra_sst_firmware_copy ... linux-reference-ssp
```

Result:

```text
firmware write failed: Invalid Argument
firmware_copy_status: 0x80000005
firmware_copy_flags: 0x00000000
```

Interpretation:

- The target did not panic.
- The request was rejected before `copy_sst_firmware_image()` recorded the
  flags, so this was a driver validation gate, not a firmware, SHIM, or SSP
  hardware failure.
- One stale `CONFIGURE_SSP` rejection remained in the `linuxLoad` validator.

Local source change:

- Build tag advanced to `2026-05-18-linux-ssp-2`.
- Removed the stale `CONFIGURE_SSP` rejection from the `linuxLoad` gate.

## 2026-05-18 - linux-reference-ssp loses host

Build tested:

- `2026-05-18-linux-ssp-2`.

Operation:

```sh
terra_sst_firmware_copy ... linux-reference-ssp
```

Observed:

- Read-only report before the operation confirmed the build tag.
- The helper did not return a success line.
- The follow-up report command produced no output.
- Ping and telnet were unreachable afterward.

Current boundary:

- `linux-reference-copy` succeeds.
- `linux-reference-load` succeeds and acknowledges firmware init IPC.
- `linux-reference-ssp` is the first failing rung after the corrected loader.

Interpretation:

- The corrected Linux firmware loader is no longer the immediate problem.
- The failure boundary has moved to `SBA_HW_SET_SSP` or the command transport
  state immediately before that IPC.
- Next work should compare our `SBA_HW_SET_SSP` payload against Linux's exact
  `sst_fill_ssp_config()` structure and command wrapper before retesting.

## 2026-05-18 - linux-reference-ssp parser-side KDL printout

The user provided the KDL screen after the `linux-reference-ssp` failure.
The visible stack was:

```text
read_firmware_uint32_le
build_sst_firmware_copy_plan
copy_sst_firmware_image
legacy_write
common_user_io
```

The fault address was a low address around `0x13`. That changes the immediate
interpretation:

- The KDL did not happen in the SSP IPC send function.
- The KDL did not happen in an SST target MMIO write.
- The KDL happened while the driver was parsing scalar fields out of the
  kernel-owned firmware image.

Local source change:

- Build tag advanced to `2026-05-18-parser-guard-1`.
- `read_uint32_le_padded()` now refuses NULL or low source pointers before
  touching bytes.
- `read_firmware_uint32_le()` now checks that the firmware base and computed
  source address are plausible kernel addresses before dereferencing.
- The firmware MMIO copy loop now rejects a low source pointer before building
  a source dword.

Next target test should not assume SSP is the failing hardware operation. First
confirm that the same `linux-reference-ssp` command now returns a normal
`B_BAD_ADDRESS` or reaches a later, better-isolated failure point.

## 2026-05-18 - parser guard did not isolate combined SSP request

Build tested:

- `2026-05-18-parser-guard-1`.

Operation:

```sh
terra_sst_firmware_copy ... linux-reference-ssp
```

Observed:

- Read-only report before the operation confirmed the build tag.
- The helper did not return a success line.
- Follow-up report produced no output.
- Ping and telnet were unreachable afterward.
- The user provided another KDL screen. The visible driver frame was now
  `copy_firmware_block`, not `build_sst_firmware_copy_plan`.

Interpretation:

- The combined `linux-reference-ssp` request is no longer a good diagnostic
  shape. It recopies firmware and then posts SSP, so a copy-path panic hides
  whether `SBA_HW_SET_SSP` is itself safe.
- Since `linux-reference-load` already succeeds in isolation, the next step
  should split the ladder:
  1. Run `linux-reference-load`.
  2. Run a new `ssp-only` operation that posts only `SBA_HW_SET_SSP` against
     the already-running firmware.

Local source change:

- Build tag advanced to `2026-05-18-ssp-only-1`.
- Added helper modes `ssp-only`, `post-ssp`, and `configure-ssp-only`.
- Added a driver path for `TERRA_SST_COPY_FLAG_CONFIGURE_SSP` alone. It refuses
  unless the current boot already has `sLastShimStartStatus == B_OK` and
  `sLastIpcAckStatus == B_OK`, then posts only `SBA_HW_SET_SSP` without parsing
  or copying firmware.

## 2026-05-18 - split SSP test still copied firmware first

Build tested:

- `2026-05-18-ssp-only-1`.

Intended ladder:

```sh
terra_sst_firmware_copy ... linux-reference-load
terra_sst_firmware_copy ... ssp-only
```

Observed:

- The read-only report confirmed the build tag.
- The `linux-reference-load` command did not return a success line.
- The next command was attempted by the script, but the telnet connection was
  reset.
- The user provided a KDL screen showing a firmware-copy-path panic again,
  not an isolated SSP-only IPC result.

New interpretation:

- The helper still sent a full firmware image for `ssp-only`, because its
  command-line shape always loaded the firmware file and wrote a request with
  a 700 KB payload.
- Even if the driver can ignore that payload, carrying it through the legacy
  write path keeps exercising the user-to-kernel transfer and firmware-copy
  setup machinery we are trying to avoid.
- Post-boot operations need a true header-only request.

Local source change:

- Build tag advanced to `2026-05-18-header-op-1`.
- `legacy_write()` now accepts `TERRA_SST_COPY_FLAG_CONFIGURE_SSP` as a
  header-only request with `firmwareSize == 0` and no payload.
- `copy_sst_firmware_image()` handles that header-only SSP operation before
  any firmware pointer validation, parsing, allocation, or copy.
- The helper now treats `ssp-only`, `post-ssp`, and `configure-ssp-only` as
  header-only operations and does not read or send the firmware file for them.

## 2026-05-18 - Linux context pivot: cached firmware and runtime state

The Linux comparison showed that the working path is not just a sequence of
register writes. The Linux SST driver lives inside a broader context:

- `808622A8` owns the LPE resources through the SST ACPI driver.
- Firmware is requested once and cached in kernel memory.
- The parsed firmware memcpy list belongs to the SST context.
- Firmware load runs under an SST state machine with locks and IPC wait blocks.
- Post-boot controls do not resend the firmware image.
- ASoC routes, DAPM events, and byte-stream wrappers surround the SSP command.

Local source change:

- Build tag advanced to `2026-05-18-cached-fw-1`.
- Added an explicit runtime state:
  - `EMPTY`
  - `FIRMWARE_CACHED`
  - `RESET`
  - `FIRMWARE_COPIED`
  - `FIRMWARE_RUNNING`
  - `SSP_CONFIGURED`
- Added persistent kernel firmware cache:
  - `sCachedFirmware`
  - `sCachedFirmwareSize`
  - `sLastFirmwareCacheStatus`
- `legacy_write()` now promotes a validated firmware payload into the persistent
  cache before running the SST loader.
- The SST loader now reads from the cached firmware image, not from the
  transient syscall buffer.
- The diagnostic report now prints the runtime state and cache status.

Reason:

- This moves the Haiku code closer to Linux's actual ownership model.
- It also reduces how often post-boot experiments re-enter the large firmware
  parser/copy path.

## 2026-05-18 - cached-fw-1 regressed firmware load

Build tested:

- `2026-05-18-cached-fw-1`.

Operation:

```sh
terra_sst_firmware_copy ... linux-reference-load
```

Observed:

- Read-only report confirmed:
  - `driver_build_tag: 2026-05-18-cached-fw-1`
  - `sst_runtime_state: 0`
  - `firmware_cache_status: 0x8000000d`
  - `firmware_cache_size: 0`
- `linux-reference-load` did not return a success line.
- Follow-up report produced no output.
- Ping and telnet were unreachable.
- The KDL screen again showed the firmware-copy path:
  - `copy_firmware_block`
  - `copy_sst_firmware_image`
  - `legacy_write`

Interpretation:

- This is not SSP evidence. The crash occurred during the firmware load rung,
  before any header-only `ssp-only` operation could run.
- The first cache refactor changed the source pointer used by the proven
  firmware loader, and that regressed a previously working path.

Local source change:

- Build tag advanced to `2026-05-18-header-op-2`.
- Keep the persistent cache/reporting fields, but return the firmware loader to
  the previously proven per-request kernel buffer as its source image.
- Keep the header-only `ssp-only` path so later post-boot operations still avoid
  sending a 700 KB payload.

### 2026-05-18 latest KDL review after cached firmware experiment

The latest photo still shows the panic in the firmware-copy path, not in the
isolated SSP path.  The visible frames match the recurring pattern:

    copy_firmware_block()
    copy_sst_firmware_image()
    legacy_write()
    common_user_io()
    x86_64_syscall_entry()

Interpretation: the cached-firmware loader experiment changed the conditions
around the previously proven Linux word-count copy path.  This is not evidence
that SSP IPC is crashing yet, because the host has continued to fault while
handling a firmware payload write.

Local correction prepared under build tag 2026-05-18-header-op-2:

    * keep the firmware cache only as diagnostics / future scaffolding
    * use the per-request kernel copy buffer again for the actual loader
    * keep the header-only CONFIGURE_SSP request path so SSP can be tested
      after a successful firmware load without resending firmware bytes
    * keep strict low-pointer and extent guards around firmware parsing

Strict local MSYS2 warning builds passed for both TerraSound.cpp and
terra_sst_firmware_copy.cpp after this correction.

### 2026-05-18 header-op-2 install attempt

Local strict builds passed for the driver and helper.  The changed files were
uploaded to `/boot/home/terra_sound_build`, and `build_install.sh` returned
without visible telnet-side errors.  A reboot was requested with:

    shutdown -r -q -d 0

Telnet did not return within the three minute wait window after the reboot.
No firmware operation was run after this install from this window.  The next
step is therefore only to confirm whether the host is at KDL, powered off, or
booted without WiFi/telnet before continuing the ladder.

### 2026-05-18 header-op-2 target result

The target was reachable after the USB-stick issue was cleared.  The read-only
report confirmed the intended installed build:

    driver_build_tag: 2026-05-18-header-op-2
    sst_runtime_state: 0
    firmware_cache_status: 0x8000000d
    firmware_cache_size: 0
    firmware_copy_status: 0x8000000d

The next rung was exactly one firmware operation:

    terra_sst_firmware_copy ... linux-reference-load

Telnet was forcibly closed immediately after that command.  No SSP-only
operation was attempted.  This means `header-op-2` did not restore the
previously proven `linux-word-count-1` load behavior.

Working conclusion: the safe next patch should remove all non-essential
firmware-cache/scaffolding work from the actual write path, leaving only the
known-good Linux word-count loader plus the smallest possible command/header
extension needed for later post-load operations.

### 2026-05-18 header-op-2 repeat KDL

Another target KDL was reported while `header-op-2` was still the installed
build.  The photo again shows the same class of stack:

    read/advance firmware helper
    copy_firmware_block()
    copy_sst_firmware_image()
    legacy_write()
    common_user_io()

No newer local `no-cache-load-1` changes had been built or installed on the
target yet.  Treat this as additional evidence that the persistent cache
experiment/scaffolding still left normal `linux-reference-load` on a regressed
firmware-copy path.

### 2026-05-18 no-padded-copy-1 planned correction

The latest user-read KDL identified `read_uint32_le_padded()` as the faulting
firmware-copy helper.  Source review confirmed that the Linux-load path had
correctly truncated block sizes to complete dwords, but the inner MMIO write
loop still called the padded helper for every word.

Local correction under build tag 2026-05-18-no-padded-copy-1:

    * normal firmware writes still use the per-request kernel firmware buffer
    * the persistent cache remains disabled for normal loads
    * firmware MMIO writes now require `payloadBytes == 4`
    * the copy loop assembles the little-endian dword directly from the
      already validated kernel buffer
    * `read_uint32_le_padded()` is no longer used by `copy_firmware_block()`

This matches the Linux `memcpy32_toio(..., count / 4)` behavior more closely:
short firmware tails are not written and are not padded into a synthetic final
MMIO dword.

### 2026-05-18 no-padded-copy-1 target result

Installed build tag:

    2026-05-18-no-padded-copy-1

Read-only report and dry-run both succeeded.  The dry-run again validated the
firmware parser and request-copy path without touching SST memory:

    firmware_copy_status: 0x00000000
    firmware_plan_status: 0x00000000
    firmware_plan: modules=1 blocks=19 selected=19 copy=0
    firmware_plan_totals: iram=75152 dram=159472 ddr=465330

Then `linux-reference-copy` was run.  The telnet connection was forcibly closed
before the prompt returned.

Interpretation: removing `read_uint32_le_padded()` from `copy_firmware_block()`
prevents that helper from being the firmware-copy fault site, but the broad
copy-only rung is still unsafe.  The next useful reduction is selected-block or
selected-range Linux-copy testing, not DSP start, SSP, codec routing, or audio
stream work.

### 2026-05-18 no-padded-copy-1 repeat copy-only KDL

A further kernel panic was reported after the `linux-reference-copy` attempt on
build 2026-05-18-no-padded-copy-1.  No DSP start, SSP configure, codec route,
or stream operation was attempted in this rung.

Current reduction:

    * read-only report succeeds
    * dry-run firmware parser succeeds
    * broad copy-only Linux firmware write still panics/resets the host

Next direction: broad all-block firmware copy must be treated as unsafe again.
The loader needs a selected-block/range ladder so each MMIO range is proven
before re-enabling a full reference copy.

### 2026-05-18 selected-linux-copy-1 planned safety gate

The helper already supports selected-block and selected-range arguments:

    terra_sst_firmware_copy <fw> <dev> linux-reference-copy <block> [limit] [offset]

Local safety patch under build tag 2026-05-18-selected-linux-copy-1:

    * broad all-block hardware writes are refused again, including Linux-load
      writes
    * dry-run and map-only broad operations remain allowed
    * selected-block Linux-copy operations remain allowed for a hardware ladder

Purpose: prevent accidental re-entry into the known broad-copy KDL path while
we identify which block/range is actually unsafe.

## 2026-07-22: DRAM map-only KDL and ACPI ownership port

Target build `2026-07-22-crash-hardening-1` passed an ordinary report read,
firmware validation, reset-only, and IRAM map-only. The immediately following
DRAM map-only request never returned. Ping and Telnet remained unavailable,
which is consistent with the target stopping in KDL. No firmware bytes were
copied and no DSP start or stream command was issued.

This isolates a crash-class problem in the raw DRAM mapping path itself. The
old diagnostic driver derived physical addresses from constants but did not
own the `808622A8` ACPI device. Linux does the opposite: `sst_acpi.c` binds to
`808622A8`, gets LPE memory resource index `0`, gets firmware/DDR memory
resource index `2`, and selects IRQ resource index `5` before firmware work.

Local build `2026-07-22-lpe-acpi-owner-1` starts the Haiku port of that model:

- `TerraSstLpe.cpp` binds to ACPI HID `808622A8`.
- The driver requests `_PS0` and walks `_CRS` through Haiku's ACPI device
  module.
- It requires the Terra layout of three fixed-memory resources and at least
  six IRQ resources.
- Resource ranges are checked for minimum size and address overflow.
- A seqlock protects the live resource snapshot used by diagnostic reads.
- The owner is kept loaded so the ACPI context survives after enumeration.
- All operational IRAM, DRAM, SHIM, mailbox, and firmware-memory address
  derivation now starts from the attached ACPI snapshot.
- The 8 KiB legacy report was removed from the kernel stack and moved to
  semaphore-protected driver storage with additional capacity for ACPI state.
- No memory is mapped automatically during attach.
- DRAM and firmware-memory operations remain disabled until the attach-only
  build is verified on the Chromebook and the previous KDL stack is captured.

The local driver and helper pass strict C++ syntax checks with warnings treated
as errors, including conversion, sign-conversion, and useless-cast warnings.
The new owner and helper also pass cppcheck warning, performance, and
portability analysis.

## 2026-07-26 - Safe-copy preflight photo identifies source-side regression

Build tested:

- `2026-07-26-safe-fw-premap-1`

Operation:

```sh
terra_sst_firmware_copy ... safe-copy
```

The user photographed the KDL screen before reboot. The relevant driver frames
are:

```text
firmware_range_is_all_zero
get_firmware_zero_fill_write_size
prepare_safe_firmware_mappings
copy_sst_firmware_image
legacy_write_locked
```

This is not an SST MMIO fault. `prepare_safe_firmware_mappings()` ran before
`reset_sst_dsp_for_firmware_copy()` and attempted to classify whole payload
blocks by reading the request's kernel firmware buffer. The page fault occurred
inside that source-byte scan, before the driver reset the DSP, mapped a target
firmware block, or performed an MMIO store.

The source history explains the regression:

- `2026-05-18-linux-word-count-1` successfully copied and booted this exact
  firmware.
- Its Linux path copied `block->size / 4` words for every non-custom block.
- It did not call `firmware_range_is_all_zero()` in Linux mode.
- Later safe-image work changed the zero-fill condition from `!linuxLoad` to
  `!linuxLoad || safeImage`.
- `safe-copy` combines `LINUX_LOAD` and `SAFE_IMAGE`, so that condition made
  the supposedly Linux-shaped path run the extra whole-block classifier.
- The premap experiment moved the same classifier even earlier and made it the
  first failing frame.

Correction prepared:

- Build tag: `2026-07-26-linux-word-source-1`.
- Remove the pre-reset mapping experiment.
- Keep the already validated fixed copy plan.
- Keep the per-request kernel firmware buffer as the source.
- Reset before firmware target access.
- Map one exact firmware block at a time.
- In Linux mode, copy only complete dwords and do not call the zero-fill
  classifier or Terra selected-range policy.
- Keep the safe flag only as authorization for the exact broad Linux word-copy
  transaction.

Expected Linux-copy totals for this firmware remain:

```text
IRAM 75152
DRAM 159472
DDR 465328
```

The DDR total is two bytes smaller than the payload total because block 1 is
103794 bytes and Linux copies only 103792 complete-dword bytes.

No target retry should occur until this correction passes the strict Haiku
build and a clean parser-only reboot gate.

## 2026-07-26: Exact R52 equivalence correction before another target run

The complete exact R52 audio references are now local:

```text
ChromiumOS kernel  72862e82e8292ef7a71217fa974779a1289d1391
coreboot           16c7b5486befd73c3e31624970ba1c97e526676f
depthcharge        bc81edff82fb19a7b905efd415847d3476e2661f
board overlays     fa240298fbf4b26fbd2824ac1254188b704f56d6
```

The earlier playback assumptions were not equivalent to that source:

* Exact R52 front-end PCM is stereo S16_LE. S24_LE applies to the separate
  SSP codec backend.
* Exact R52 does not contain the later temporary 240-frame period constraint.
  Haiku may use 240 frames as an intentional 5 ms period, which is 960 bytes,
  not 1,920 bytes.
* The packed stream-one timestamp address is `0xff34484c`, not the stale
  experimental value `0xff344850`.
* Terra UCM enables only `codec_out0 <- pcm0_in` for this playback path and
  uses gain ramp 50.
* The SST busy interrupt must remain masked while START state is being
  published, then be unmasked. The previous code never performed that final
  unmask.
* DROP and FREE contain only the eight-byte DSP header. The previous DROP
  added a two-byte payload.
* The kernel playback path must own the exact RT5650 reset, five private
  patches, ASRC4 and RT5650 patches, AIF1/TDM/PLL configuration, Terra UCM
  speaker mixers, and focused DAPM power sequence.

The source-equivalent candidate is now recorded under build tag
`2026-07-26-r52-equivalent-speaker-3`. The final codec review also added
Haiku I2C bus ownership, the exact Linux depop and bias settling sequence, and
single-instance SST ownership. The production workflow no longer installs a
second copy under `drivers/bin`; firmware, reports, and playback use the one
device-manager instance. The native build passed on hrev59869 with Haiku GCC
13.3.0, and the retrieved artifacts matched the target manifest. The full
source evidence and target-test gate are in
`docs/linux_haiku_equivalence_audit.md`.

## 2026-07-26: Source-equivalent target test

The target workflow built and installed
`2026-07-26-r52-equivalent-speaker-3`, removed the active legacy duplicate,
and rebooted cleanly. The target artifact hashes were:

```text
terra_sound                 b9de49cb622a95cce94540881d8f56951dac155c68908c8eabe4c8e867b81896
terra_sst_lpe               6650c8db38ef640682b6eea7c7135a844c324f9046f03d3e8005f6288d81e6b7
terra_sst_firmware_copy     19cd09cf2b189b15ed1075c6cff9a350f3bdc13d9cce5e3ac6b84ba163f6971b
terra_media_tone_test       8714d55da9411d17ad2a8ebe4b24e033827cbb519c34374b5663c6f8529973ec
```

The reboot verification found one node at
`/dev/audio/hmulti/terra_sound/0`, the expected ACPI memory resources and IRQ
29, RT5650 IDs `0x10ec` and `0x6419`, and successful parser-only validation of
all 701,694 firmware bytes.

The exact guarded firmware load succeeded without a kernel fault:

```text
flags             0xc0300007
IRAM copied       75152
DRAM copied       159472
DDR copied        465328
firmware init IPC acknowledged
runtime           4
```

The subsequent one-second Media Kit tone request started the complete playback
path. At the external 12-second bound, the driver reported:

```text
codec initialized=yes playback=yes
interrupt installed=yes irq=29
runtime=5 buffers=yes ssp=yes route=yes
stream allocated=yes running=yes
period=2137 underrun=0 unknown=0
last async command=0x000a pipe=0x90
```

The period count and 5 ms geometry account for about 10.7 seconds of clean
buffer exchange. The machine remained reachable and did not enter KDL.

The tone client did not return from Media Kit teardown before the external
timeout, so it exited with status 124 without printing callback totals. A
read-only follow-up found no remaining tone process. Media Server and the media
add-on server still owned the global audio output, and the driver continued to
acknowledge clean period interrupts. This is enough to verify the SST
transport and multi_audio buffer-exchange implementation, but not audible tone
output or the driver's final-close DROP/FREE path.

Testing stopped at that bounded userland timeout. No service restart, second
playback attempt, additional firmware command, or raw hardware operation was
performed.

## 2026-07-26: Media Kit clock failure identified

The full current-boot syslog explains the tone client's timeout. Both the tone
producer and `media_addon_server` entered the debugger:

```text
DEBUGGER: BTimeSource::RealTimeFor: performance time too large
```

This is not an SST firmware or codec crash. Haiku's
`MultiAudioNode::_OutputThread()` calls `BufferExchange()` but ignores its
return status. Its local `multi_buffer_info` initializes only the info size and
two cycle fields. When the Terra driver returned `B_NO_INIT` before firmware
was ready, the add-on continued with uninitialized `played_real_time` and
`played_frames_count` fields and retried without any pacing. Those values were
fed to `TimeComputer`, which corrupted the physical output time source and put
both Media Kit control threads into the debugger.

The eventual death of `media_addon_server` closed the driver normally. The
read-only report afterward showed runtime state 4, codec playback off, no
installed interrupt handler, no allocated or running stream, no buffers, no
SSP route, and no teardown error. This confirms that DROP, FREE, route removal,
SSP shutdown, codec shutdown, and DMA release completed after final close.

Candidate build `2026-07-26-r52-media-clock-1` makes these corrections:

* A pre-firmware exchange returns a complete software-paced 5 ms clock record
  without touching SST, codec registers, or DMA hardware.
* The frame clock remains monotonic when the hardware pipeline takes over.
* The cycle starts at hardware buffer zero and the first period interrupt
  advances to buffer one, matching Haiku HDA's current-buffer convention.
* Timeout and underrun paths preserve valid exchange timestamps because
  MultiAudioNode ignores the returned error status.
* The device report counts software and fallback exchanges and records nonzero
  bytes and a checksum from each completed hardware period.
* The bounded tone helper emits unbuffered start, data-disabled, and stop
  markers so a later timeout identifies the exact lifecycle step.

The corrected driver passes strict local GCC and Clang syntax gates, cppcheck,
shell syntax validation, PowerShell parsing, and `git diff --check`. The native
target build did not run because the Chromebook became unreachable while an
earlier read-only `/boot/home` file search was still active. No new driver was
installed and no audio hardware command was sent after that loss of contact.

## 2026-07-26: Media-clock firmware-copy regression and R52 mapping correction

Build `2026-07-26-r52-media-clock-1` later built, installed, and booted. Its
read-only verification passed and showed no copied firmware. The first exact
guarded firmware load then stopped the machine in KDL. The photographed driver
frames are:

```text
get_firmware_write_target()
copy_firmware_block()
copy_sst_firmware_image()
legacy_write_locked()
terra_sound_write()
```

This is an audio-driver failure. It is unrelated to the separate login-team VM
assert photographed during an earlier reboot.

Binary comparison:

```text
speaker-3 terra_sound
  b9de49cb622a95cce94540881d8f56951dac155c68908c8eabe4c8e867b81896

media-clock-1 terra_sound
  c18657990ccd00fce08492e42128c9d52de721b8441f41d4a26233d9ecc2d859
```

The compiled instruction bodies and stack-frame sizes of
`get_firmware_write_target()`, `copy_firmware_block()`,
`copy_sst_firmware_image()`, and `legacy_write_locked()` are identical between
the surviving and crashing binaries, apart from normal relocated addresses.
The Media Kit clock work did not directly modify the firmware-copy routine.
The result is still a regression because the test exposed a latent unsafe path
that the earlier equivalence audit had incorrectly accepted.

The missed R52 difference is mapping ownership:

* R52 `sst_acpi.c` maps IRAM, DRAM, SHIM, mailbox, and DDR once during the
  `808622A8` ACPI probe.
* R52 stores all five pointers in the SST context for the device lifetime.
* R52 `sst_loader.c` writes to `ctx->{iram,dram,ddr} + ram_offset`.
* Reset, IPC, and interrupt handling reuse `ctx->{shim,mailbox}`.
* R52 does not create and delete a virtual mapping for each firmware block or
  IPC transaction.

The Haiku ACPI owner had started claiming the correct device and physical
resources, but the sound driver still created and deleted operational mappings
on demand. Earlier May notes explicitly identified this as non-equivalent
before ACPI ownership existed. The later audit failed to revisit mapping
lifetime after ownership was added.

Local candidate `2026-07-26-r52-owner-mapping-1` corrects that architecture:

* The ACPI owner maps all five R52 SST regions uncached after validating the
  exact resource extents.
* The synchronized owner snapshot publishes their kernel pointers and sizes.
* Firmware copy forms the destination directly from the stable mapping and
  checked RAM offset.
* SHIM reset/start, DCCM, mailbox IPC, stream commands, and the interrupt
  handler reuse the same owner mappings.
* Operational SST code no longer creates or deletes VM areas.
* `get_firmware_write_target()` is removed.

Local cppcheck, shell syntax, and `git diff --check` gates pass.

## 2026-07-27: Stable mapping retest and Media Kit clock priming

The owner-mapping build compiled natively, installed, rebooted, and passed the
read-only resource and parser gate. All five stable mappings matched the exact
R52 resource sizes. A single guarded `safe-load` then copied and initialized
the firmware without a page fault:

```text
IRAM copied: 75152
DRAM copied: 159472
DDR copied: 465328
runtime: 4
```

The subsequent bounded playback still reached
`BTimeSource::RealTimeFor: performance time too large`. The post-test period
count initially looked too fast, but its frame total and wall-time span showed
the expected 200 periods per second. SST fragment programming, the 240-frame
period, and interrupt acknowledgement were not the problem.

The remaining race was in first-exchange ordering. MultiAudioNode calls
`PublishTime(-50, 0, 1.0f)` before starting its output thread. If the first
`B_MULTI_BUFFER_EXCHANGE` synchronously performs the full codec and DSP setup,
a producer can schedule against that provisional time source while setup is
still running. TimeComputer then receives its first hardware timestamp and
rebases performance time near zero, leaving the already scheduled event more
than Haiku's allowed float-precision window away.

Build `2026-07-27-r53-media-prime-1` returns one complete software-paced 5 ms
exchange after `B_MULTI_GET_BUFFERS` and before synchronous pipeline setup.
This does not touch firmware, MMIO, the codec, or DMA. It only establishes the
time-source base that MultiAudioNode expects before producers can schedule.

Target result:

```text
safe firmware load status: 0
tone process status: 0
tone callbacks: 200
tone frames: 48000
format error: no
software exchanges: 1
fallback exchanges: 0
underruns: 0
unknown interrupts: 0
```

The helper printed `TERRA_TONE_STOPPED` and
`TERRA_BOUNDED_TONE_COMPLETE` before the external 12-second bound. No tone
process remained. The current boot log contains no `BTimeSource` debugger
entry, page fault, assertion, or panic. Media Server retains its normal global
output stream after the short producer exits, so the SST stream and codec
remain active until the output node is closed. Audible output still needs
human confirmation.

## 2026-07-27: Headphone-to-microphone analog evidence

The Chromebook moved to `192.168.250.3`. Its headphone jack was connected to
the Windows development machine's Realtek microphone input. A six-second
48 kHz mono recording covered one complete bounded 440 Hz tone request.

The software and driver side completed:

```text
tone process status: 0
callbacks: 200
frames generated: 48000
format error: no
nonzero shared-ring periods: 201
SST underruns: 0
SST unknown interrupts: 0
```

The captured analog signal did not contain the requested tone:

```text
capture peak: -36.0 dBFS
best 440 Hz window RMS: -49.8 dBFS
440 Hz above neighboring bins: 0.7 dB
440 Hz rise over baseline: 0.0 dB
```

This separates the playback result into two proven parts. Media Kit delivered
nonzero PCM to the Terra driver's shared ring, and the SST stream continued
producing clean period interrupts. The Chromebook headphone jack did not
produce a detectable 440 Hz analog signal.

That result agrees with the active codec source. `TerraRt5650Codec.cpp`
explicitly implements only the internal-speaker playback path and excludes
headphone and jack policy. Exact R52 Linux routes the external headphone
endpoint through `HPOL` and `HPOR`, which the current Haiku component never
enables. The analog result therefore proves that headphone playback is not
implemented by this build; it does not disprove the separately routed internal
speakers.

The retained WAV and analysis are under
`out/playback-evidence/20260727_064603`.

## 2026-07-27: R54 headphone route and side-effect-register correction

Build `2026-07-27-r54-headphone-1` ported Terra's exact R52 headphone route:

- `DAC L1/R1 -> HPOVOL MIXL/R -> HPO MIX -> HP amp -> HPOL/HPOR`
- the active-low UCM mixer and channel switches
- the HP volume, mixer, LDO2, JD1, and microphone-detection DAPM supplies
- the RT5650-specific charge-pump, depop, DCC, and amplifier sequence
- Terra's CRAS headphone cap of -13.5 dB
- explicit removal of the reset-on class-D bits while headphones are selected

The strict in-memory RT5650 register model verified startup, shutdown, and an
injected mid-depop rollback before installation. The first hardware attempt
did not crash or enter the debugger. It failed safely with:

```text
pipeline status:       0x80000010
SST runtime:           4
stream allocated:      no
period IRQ installed:  no
nonzero PCM periods:   0
codec playback:        no
headphone amp:         stopped
```

The bounded producer returned normally but reported `TERRA_TONE_DATA_DISABLED`.
The recorded WAV contained a broadband transient with a -5.5 dBFS peak, not a
coherent 440 Hz signal. The driver never observed PCM in its shared ring, so
that capture is not an analog playback result.

Review against Linux found that R54 used checked write-and-readback operations
for the active depop, charge-pump, and private headphone registers. Linux R52
uses `snd_soc_write()` or `regmap_write()` once for those side-effect
registers. Immediate reads are not part of the proven sequence and can occur
while the analog circuit is transitioning.

Build `2026-07-27-r55-headphone-io-1` therefore retains write-status checking
but removes the extra readbacks from that analog sequence. It also preserves
the exact codec failure stage, register, value, and status before rollback,
plus the high-level SST pipeline stage. Its strict native build and all
offline register-model tests passed. Artifact:

```text
terra_sound  cad70fe7326396afaa3227c8917299b9cc4a3a8dc1564ed740743d3b51a0d687
```

R55 was installed at
`/boot/home/config/non-packaged/add-ons/kernel/drivers/audio/terra_sound`.
It requires a manual cold boot because the preceding software reboot request
hard-locked without producing a panic or debugger entry.

## 2026-07-27: R55 and R56 stable transport result

After the manual boot, R55 completed its guarded firmware load and bounded
playback without a kernel panic. Removing the unnecessary 100 ms delay after
DSP acknowledgement produced R56, tagged
`2026-07-27-r56-linux-ack-1`. Its pipeline setup completed in 445 ms.

The post-test report provided a durable separation between PCM transport and
analog output:

```text
runtime state: 5
period interrupts: 21423
software exchanges: 1
hardware exchanges: 21423
fallback exchanges: 0
nonzero periods during tone: 201
underruns: 0
```

The captured microphone input did not contain a coherent 440 Hz tone. Media Kit
therefore filled nonzero shared-ring periods and SST consumed them at the
expected interrupt cadence, but the downstream DSP, SSP, and codec path did not
produce a detectable headphone signal.

The retained R56 capture is:

```text
out/playback-evidence/20260727_103717/chromebook-headphone-loopback.wav
SHA-256 455B390D1E3D70BB2DC800DFE7CC103D9D0D68C79CBBC71C2FCE5D02641CDB26
```

## 2026-07-27: R57 gain-cell correction and hard lock

Comparison with the exact R52 `sst-atom-controls.h` found that the driver had
reused software-mixer endpoint IDs for gain cells:

```text
incorrect mixer endpoint    correct gain instance zero
0x90ff media1_in            0x9000
0x8dff pcm0_in              0x8d00
0x02ff codec_out0           0x0200
```

The low `0xff` byte is `SST_DEFAULT_CELL_NBR` for the software mixer. Linux gain
controls use `path_index | instance_id`, and Terra UCM selects instance zero.
Its 80 percent setting maps to unity gain in the R52 -1440 to 360 range; the
UCM ramp value is 50 and the gain switch is not muted.

R57, tagged `2026-07-27-r57-gain-cell-1`, built natively, passed the offline
codec model, installed, rebooted, and passed parser and ownership verification.
Its driver SHA-256 was:

```text
2A21682A571818C9AE9B539A19DB7A023CB03DD9AE033F6D5E8A1EF577D8E5E5
```

One guarded safe-load completed and left the driver at runtime state 4. The one
actual recorded playback request then printed:

```text
TERRA_TONE_STARTED performance_time=6885 latency=16349
```

No data-disabled, stopped, or completion marker followed. Telnet and TCP port
23 stopped responding, so the machine was treated as hard locked. No remote
reboot, second playback request, service restart, or additional hardware
command was attempted.

The final 6.986-second, 48 kHz mono capture is:

```text
out/playback-evidence/20260727_r57_gain_cell/chromebook-headphone-loopback-r57-final.wav
SHA-256 4F6C490AE968A99916E1353B4E098F0EDD3C96F7C073EE35E7CB3A5EB5FA0FFA
```

It contains a -5.41 dBFS near-DC transient beginning around 6.4 seconds, not a
tone. The strongest 440 Hz window is -50.59 dBFS and 4.05 dB below the mean of
the neighboring 400 and 480 Hz components. The complete analysis is retained
beside the WAV in `analysis.txt`.

## 2026-07-27: R58 post-allocation gain correction

The post-lock source review found a second, independent gain mismatch:

* R52 defines `media1_in` as a dynamic front-end path created by
  `ALLOC_STREAM`.
* Its `media1_in` DAPM widget has no event that sends gain during route power.
* `sst_media_prepare()` allocates the stream.
* `soc_pcm_prepare()` subsequently powers the stream and calls the CPU DAI
  digital-unmute callback.
* `sst_media_digital_mute()` sends the `media1_in` gain at that point, before
  trigger START.

R57 sent the corrected `0x9000` gain during route setup, before firmware had
created the Media1 pipe. That is the most direct source mismatch in the
hard-lock path, although the lock prevented a final driver report that could
identify the exact IPC where firmware stopped.

Local candidate `2026-07-27-r58-post-alloc-gain-1` now uses:

```text
static route and gains -> ALLOC_STREAM -> media1_in gain -> START_STREAM
```

The static `pcm0_in` and `codec_out0` gains remain in route power-up. Exact
Terra coreboot source was also checked and confirms that platform clock zero is
already configured as an always-running 19.2 MHz LPE codec clock, so no
speculative PMC clock write is justified.

R58 passes local whitespace and static source checks. It has not been built,
installed, or tested because the target remains hard locked.

## 2026-07-27: R59 second offline pre-live audit

No target operation was performed during this pass. The exact R52 transport,
firmware, interrupt, DAPM, machine, and RT5650 sources were compared again
with the Haiku implementation before allowing another live build.

The transport command encoding and hardware lifetime path still reconcile with
R52. The review found three local implementation problems:

* Static route IPC used signal-flow ordering instead of Linux's actual DAPM
  widget sequence classes. R59 sends codec_out0 setup, the mixers, then the
  path widgets and uses the corresponding path-before-mixer shutdown order.
* GET_BUFFERS could race final close while copying descriptors from the shared
  area. It now holds the operation semaphore until every user copy completes
  and publishes the configured state only on complete success.
* BUFFER_EXCHANGE could race final close while waiting on the period semaphore
  or inspecting the kernel buffer clone. It now retains the operation
  semaphore through the bounded wait and result copy. The ISR remains
  independent of that semaphore.

Haiku's USB audio source was used to settle the shared-area ownership question.
Its public `create_area(B_ANY_ADDRESS)` plus kernel `clone_area()` pattern is
the correct precedent, so no private VM API was introduced.

Candidate `2026-07-27-r59-prelive-audit-1` passes strict GCC syntax and warning
checks, GCC `-fanalyzer`, the RT5650 register-model test, focused cppcheck,
script parsing, static order and lifetime assertions, and `git diff --check`.
It remains unbuilt and uninstalled on the target. R57 must not be replayed.

## 2026-07-27: R57 panic identified as x86-64 red-zone corruption

The retained crash photograph shows `aud_io output` faulting at address `0x14`
in `fill_sst_dsp_header()+0x42`, called from stream allocation and
`B_MULTI_BUFFER_EXCHANGE`.

The exact R57 binary instruction at that offset is:

```text
mov %dx,0x4(%rax)
```

The header pointer had therefore changed to `0x10`. R57's disassembly explains
how: the standalone build omitted Haiku's mandatory `-mno-red-zone` kernel
flag. The leaf helper stored its pointer and scalar arguments below `rsp`
without reserving a stack frame, where interrupt entry may overwrite them.

All retained standalone Terra driver artifacts have the same build defect.
This is independent of the SST and RT5650 source-equivalence findings and is a
credible common cause for several timing-sensitive historical crashes.

R60, tagged `2026-07-27-r60-kernel-abi-1`, applies Haiku's relevant kernel C++
flags to every sound-driver and LPE-owner object. The native build script now
disassembles the header helper and stops unless it reserves stack space. The
gate rejects a locally generated red-zone probe and accepts the corresponding
`-mno-red-zone` object.

## 2026-07-27: R60 native build and guarded live result

R60 compiled natively on hrev59869 with GCC 13.3.0. The target-side gate and a
separate inspection of the linked module both confirmed that
`fill_sst_dsp_header()` reserves 24 bytes below `rsp` before spilling its
arguments. Both kernel modules retain their `_KERNEL_` dependencies.

Installed artifact hashes:

```text
terra_sound                 37dea1ae2d696a032ab207477b59863dce86b0467fc3dca6480bd829cd8f1904
terra_sst_lpe               12ff19fbe001bdaedb84ccd45ef36a0f11a194870959a626bc57e7f1b8bb33c6
terra_sst_firmware_copy     19cd09cf2b189b15ed1075c6cff9a350f3bdc13d9cce5e3ac6b84ba163f6971b
terra_media_tone_test       1c37d0b46e1f28c82ae3c05dbbf2f8b6a3c1b27feab166e3c661a75816e05f03
```

The fresh boot published the Terra multi_audio node and reported all five
Linux-lifetime SST mappings. A single guarded firmware load returned status
zero and reached runtime state 4:

```text
IRAM copied       75152
DRAM copied       159472
DDR copied        465328
firmware status   0x00000000
```

No kernel panic or page fault appeared. The one bounded tone client was then
run under a 12-second target-side timeout. It returned status 124 without a
tone marker because the request failed in Haiku userland:

```text
debug_server: Thread 239 entered the debugger: Segment violation
mixer.media_addon AudioMixer::Connected() + 0x126
```

The driver report after that failure proved that the mixer never reached
Terra:

```text
runtime           4
buffers           no
pipeline attempted no
stream allocated  no
software exchanges 0
hardware exchanges 0
period interrupts 0
```

The machine remained reachable. No second playback request, media-service
restart, or additional hardware operation was attempted.

## 2026-07-27: telnetd panic is an hrev59869 VM-cache defect

The later `telnetd` panic photograph shows no Terra audio frame. It fails in
`VMCache::Delete()` during team teardown because a modified page reaches
`vm_page_free_etc()`.

Exact hrev59869 source review traced this to commit `3bfaa91290`. That change
made the free path reject modified pages after their cache reference has been
cleared and updated `_FreePageRange()` to move such pages to the cached state.
It did not add the same transition to `VMCache::Delete()`. The standalone
patch under `patches/haiku/` supplies that missing transition and passes an
apply check against the tagged source.

Until a patched kernel is installed, use one Telnet session for a related
command group. Process exit itself is the trigger boundary, so repeatedly
opening short sessions unnecessarily increases exposure. This containment
does not alter the audio driver.

## 2026-07-27: R72 valid loaded pass

The final Linux comparison found no mismatch in multi_audio cycle semantics,
PCM allocation geometry, firmware channel map, gain payload, gain mute
semantics, route order, SSP payload, RT5650 DAI format, TDM slot assignment,
PLL/ASRC setup, headphone mixer controls, or the RT5650 depop sequence.

One bounded test reused the active runtime-state-5 firmware and made no
installation or restart. It completed cleanly:

```text
callbacks                        200
frames                         48000
nonzero periods             402 -> 603
period interrupts        679871 -> 683405
firmware underruns                 0
unknown interrupts                 0
ring minus hardware bytes       1920
```

The live codec snapshot and SSP status retained the expected values. No
panic, debugger entry, hard lock, or Media Kit crash occurred.

The simultaneous microphone recording did not contain a coherent 440 Hz
component. Its two channels measured about -97.9 dBFS at the best 440 Hz bin
with less than 0.7 dB prominence. Combined with the earlier live BCLK, frame
sync, MCLK, and nonzero TXD evidence, this confines the remaining fault to
the codec receive/DAC/headphone path or the external analog measurement. It
does not support another firmware, DMA, IRQ, buffer-exchange, gain, or SSP
change.

## 2026-07-27: R72 status captured during nonzero playback

One evidence-only pass read the report 350 ms into the bounded loud tone.
It made no installation, firmware, or service change. The producer completed
200 callbacks and 48,000 frames with status zero.

The report observed 960 nonzero bytes in the 960-byte completed period and
checksum `0x9832d608`. The physical pad sampler saw both logic states on MCLK,
BCLK, frame sync, and TXD, including 306 TXD transitions. Firmware ring and
hardware byte counts remained exactly 1,920 bytes apart. Underrun and unknown
interrupt counts remained zero. Every reviewed codec register retained the
intended state while these nonzero samples were present.

The transcript is retained in:

```text
out/playback-evidence/20260727_r72_in_tone_status/telnet.txt
```

## 2026-07-27: R73 explicit AD/DA reset value

ChromeOS Depthcharge and current Linux both explicitly write
`AD_DA_MIXER = 0x8080` after reset. Local candidate
`2026-07-27-r73-ad-da-reset-1` now does the same with a read-back check.
The register-model test requires an actual write and passes under strict GCC
warnings.

R72 already reported `0x8080` on this boot, so the correction is preventive
and is not presented as the explanation for the silent analog capture. R73
has not been installed.

## 2026-08-09: Focused R82 speaker pass

One guarded firmware load and one five-second loud Media Kit tone were run on
the exact installed R82 driver after more than four days of stable uptime.
The tone completed 1,001 callbacks and 240,240 frames. During playback the
driver reported a complete 960-byte nonzero period, active SSP2 TXD, the
speaker route and class-D stage enabled, 537 hardware period interrupts, and
zero underruns or unknown interrupts. The post-tone count reached 1,089.

The synchronized room-microphone capture contained no coherent 440 Hz line.
No current-boot panic, page fault, debugger entry, or Media Kit failure was
present. The result agrees with the R78 through R82 evidence and leaves no
source-backed software correction to apply. The next useful distinction is a
known-good Linux speaker test or a powered-off physical inspection of the
speaker connector, speaker assembly, SPKVDD rail, and SPOL/SPOR waveform.

Evidence is retained under:

```text
out/playback-evidence/20260809_focused_speaker_pass1
```

/* end of audio_probe_notes.md */
