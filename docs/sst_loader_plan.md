# Terra SST Loader Plan

## Scope

This note describes the next write-capable step for the Asus C202S internal
audio driver. It exists so the loader is built deliberately instead of being
smuggled into a diagnostic read path.

## Current Hardware Facts

The safe `terra_sound` diagnostic driver confirms:

```text
RT5650 codec: present on I2C bus 1, address 0x1a
LPEA ACPI node: present and enabled
LPE host MMIO: 0x91000000 length 0x00200000
LPE DDR resource: 0x20000000 length 0x00200000
SHIM, SSP2, mailbox windows: readable
```

The unsafe lesson is also important: reading extra LPE blocks from a devfs
`read()` hard locked the target. The loader must therefore avoid exploratory
bulk MMIO access and must never perform write-capable bring-up as a side
effect of ordinary file reads.

## Linux Loader Model

The Linux Atom SST path for `808622A8` selects:

```text
firmware: intel/fw_sst_22a8.bin
machine:  cht-bsw-rt5645
codec:    RT5650 through rt5645-aif1
cpu DAI:  ssp2-port
```

The Linux firmware boot sequence is:

```text
1. Request and validate intel/fw_sst_22a8.bin.
2. Parse the $SST firmware header.
3. Build a copy list for IRAM, DRAM, and DDR blocks.
4. Assert/reset the DSP through SHIM CSR.
5. Copy firmware blocks into LPE memory.
6. Write the DDR base and BSS reset flag into DRAM/DCCM.
7. Start the DSP through SHIM CSR.
8. Wait for firmware IPC completion.
```

## Firmware Copy Plan

The staged firmware parses cleanly on the Haiku target:

```text
signature: $SST
file_size: 701662
modules: 1
file_format: 256
module 0: signature=$SST size=701642 blocks=19 type=65535 entry=0x00000000
```

The block targets are:

```text
block 0:  CUSTOM_INFO size=1384   offset=0xffffffff
block 1:  DDR         size=103794 offset=0x00001000
block 2:  DDR         size=361280 offset=0x0001a580
block 3:  IRAM        size=352    offset=0x00000000
block 4:  IRAM        size=364    offset=0x00000400
block 5:  IRAM        size=8      offset=0x0000057c
block 6:  IRAM        size=8      offset=0x0000059c
block 7:  IRAM        size=8      offset=0x000005bc
block 8:  IRAM        size=8      offset=0x000005dc
block 9:  IRAM        size=8      offset=0x000005fc
block 10: IRAM        size=4      offset=0x0000061c
block 11: IRAM        size=8      offset=0x0000063c
block 12: IRAM        size=4      offset=0x00000658
block 13: IRAM        size=24     offset=0x0000065c
block 14: IRAM        size=8      offset=0x0000067c
block 15: IRAM        size=74348  offset=0x000006a0
block 16: DRAM        size=28944  offset=0x00000010
block 17: DRAM        size=130528 offset=0x00007120
block 18: DDR         size=256    offset=0x00080000
```

The loader should skip `CUSTOM_INFO` during memory copying, just as Linux does.

The target-side parser also reports the aggregate bounds the kernel loader
should enforce before writing anything:

```text
copy_totals: iram=75152 dram=159472 ddr=465330
copy_extents: iram_end=0x0001290c dram_end=0x00026f00 ddr_end=0x00080100
```

## Write-Capable Loader Rules

The first write-capable implementation should be an explicit control path, not
an open or read side effect.

Required guard rails:

```text
1. Refuse to run unless the firmware header and all block bounds validate.
2. Refuse IRAM copies outside the confirmed IRAM window.
3. Refuse DRAM copies outside the confirmed DRAM window.
4. Refuse DDR copies outside the 0x200000-byte DDR resource.
5. Map only the exact LPE regions required by the copy plan.
6. Snapshot SHIM CSR before and after each reset/start write.
7. Time out firmware IPC wait and report the last SHIM IPC registers.
8. Leave ordinary /dev/audio/terra_sound/0 reads read-only forever.
```

## SHIM CSR Writes

Linux uses the Merrifield-style reset/start helpers for Cherry Trail/Braswell
SST firmware loading.

Reset:

```text
csr = read64(SHIM + 0x00)
csr |= 0x7
write64(SHIM + 0x00, csr)
csr = read64(SHIM + 0x00)
csr &= ~0x1
write64(SHIM + 0x00, csr)
```

Start:

```text
csr = read64(SHIM + 0x00)
csr |= 0x7
write64(SHIM + 0x00, csr)
csr = read64(SHIM + 0x00)
csr |= 0x800
csr &= ~0x5
write64(SHIM + 0x00, csr)
```

Those writes are the first high-risk operation. They should be done only after
the firmware copy path has been built and after the user explicitly asks us to
try a DSP boot.

## Next Implementation Step

Create a separate `terra_sst_loader` device or a private ioctl on
`terra_sound` that supports:

```text
TERRA_SST_IOCTL_VALIDATE_FIRMWARE
TERRA_SST_IOCTL_COPY_FIRMWARE_ONLY
TERRA_SST_IOCTL_BOOT_FIRMWARE
TERRA_SST_IOCTL_STATUS
```

Start with `VALIDATE_FIRMWARE` only. Add `COPY_FIRMWARE_ONLY` next, but do not
start the DSP until the copy path reports exact byte counts and bounded writes.

## Hardware Write Attempts

### Attempt 1: full firmware copy

The first write-capable driver accepted a complete firmware image written to
`/dev/audio/terra_sound/0`. The write path validated the `$SST` header and then
attempted to copy every non-`CUSTOM_INFO` block to its target memory window.

The target hard locked before returning from:

```text
/boot/home/terra_sst_firmware_copy
```

The first copied block in that mode would have been DDR:

```text
block 1: DDR size=103794 offset=0x00001000
```

Initial suspicion was therefore DDR host resource handling.

### Attempt 2: IRAM-only firmware copy

The driver was then changed so the helper could request selective memory
classes:

```text
iram
dram
ddr
iram+dram
all
```

After installing the selective driver and rebooting, a normal diagnostic read
was healthy. The next command requested only IRAM blocks:

```text
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  iram
```

The target hard locked during that write as well. That means the problem is
not specific to the DDR ACPI resource.

The first actual copied block in IRAM-only mode would have been:

```text
block 3: IRAM size=352 offset=0x00000000
host address: 0x910c0000
```

### Current interpretation

The driver can safely map and read SHIM, SSP2, and mailbox windows, but the
first firmware memory write path is not safe yet.

Likely causes, in descending order:

```text
1. LPE IRAM/DRAM writes require Linux's reset sequence before access.
2. The LPE memory windows need a different cache/mapping mode on Haiku.
3. Mapping tiny physical regions repeatedly from the write path is unsafe.
4. The first IRAM page is not writable until another LPE clock gate is enabled.
```

The next attempt must be smaller than `iram` mode:

```text
1. Add selected-block copy support.
2. Try only block 3: IRAM offset 0x00000000, size 352.
3. If that locks, try one 32-bit write/read to IRAM offset 0.
4. If that locks, stop copying firmware and implement the Linux SHIM reset
   sequence before IRAM writes.
```

### Attempt 3: selected IRAM block 3

The driver and helper were changed again so one firmware block can be selected
by index. After reboot, the normal diagnostic report was healthy, then this
command requested only block 3:

```text
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  iram \
  3
```

The target hard locked during that write. Block 3 is the first IRAM payload:

```text
block 3: IRAM size=352 offset=0x00000000
host address: 0x910c0000
```

This narrows the failure to the first write into LPE IRAM. More firmware
slicing will not help until the LPE RAM write preconditions are understood.

The next code should implement an explicit reset-before-write experiment using
only SHIM CSR, because Linux resets the DSP before copying firmware blocks.

### Attempt 4 plan: SHIM reset, then selected IRAM block 3

The next driver revision adds a `RESET_FIRST` request flag. This flag is only
honored for explicit firmware-copy writes and still does not start the DSP.

The intended command is:

```text
/boot/home/terra_sst_firmware_copy \
  /boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
  /dev/audio/terra_sound/0 \
  reset+iram \
  3
```

The driver records these breadcrumbs in the normal diagnostic report:

```text
shim_reset_status
shim_reset_csr before/asserted/released
firmware_copy_flags
firmware_copy_selected_block
firmware_copy_last_block
```

If the reset returns but the selected block copy still locks, the fault remains
IRAM write access. If the reset itself locks, the SHIM CSR sequence or mapping
mode needs more work before firmware memory writes can be attempted again.

### Attempt 4 result: reset-first block 3 succeeded

The reset-before-copy experiment survived and copied the first IRAM block:

```text
firmware copy request accepted: 701694 firmware bytes, flags=0x80000001 selected_block=3
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80000001
firmware_copy_selected_block: 3
firmware_copy_last_block: module=0 block=3 type=1 offset=0x00000000 size=352
shim_reset_status: 0x00000000
shim_reset_csr: before=0x0000790001e40001 asserted=0x0000790001e40007 released=0x0000790001e40006
firmware_copy_totals: iram=352 dram=0 ddr=0
firmware_copy_extents: iram_end=0x00000160 dram_end=0x00000000 ddr_end=0x00000000
```

This confirms the most important precondition discovered so far:

```text
LPE IRAM writes are unsafe before the Linux SHIM reset sequence.
LPE IRAM writes are safe after the reset sequence, at least for block 3.
```

The next test should use the same `reset+iram` mode without a selected block,
which copies all IRAM blocks while still leaving DRAM, DDR, and DSP start
disabled.

### Attempt 5 result: reset-first all IRAM succeeded

After fixing the diagnostic accounting so skipped blocks are not counted,
`reset+iram` copied all IRAM firmware blocks successfully:

```text
firmware copy request accepted: 701694 firmware bytes, flags=0x80000001 selected_block=4294967295
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80000001
firmware_copy_selected_block: 4294967295
firmware_copy_last_block: module=0 block=15 type=1 offset=0x000006a0 size=74348
shim_reset_status: 0x00000000
shim_reset_csr: before=0x0000790001e40001 asserted=0x0000790001e40007 released=0x0000790001e40006
firmware_copy_totals: iram=75152 dram=0 ddr=0
firmware_copy_extents: iram_end=0x0001290c dram_end=0x00000000 ddr_end=0x00000000
```

The next escalation is `reset+dram`, which should copy only DRAM blocks 16 and
17.

### Attempt 6 result: reset-first DRAM succeeded

`reset+dram` copied the two DRAM firmware blocks successfully:

```text
firmware copy request accepted: 701694 firmware bytes, flags=0x80000002 selected_block=4294967295
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80000002
firmware_copy_last_block: module=0 block=17 type=2 offset=0x00007120 size=130528
shim_reset_status: 0x00000000
shim_reset_csr: before=0x0000790001e40006 asserted=0x0000790001e40007 released=0x0000790001e40006
firmware_copy_totals: iram=0 dram=159472 ddr=0
firmware_copy_extents: iram_end=0x00000000 dram_end=0x00026f00 ddr_end=0x00000000
```

The next escalation is `reset+ddr`, which tests only the separate ACPI DDR/IMR
resource at `0x20000000`.

### Attempt 7 result: reset-first DDR succeeded

`reset+ddr` copied the DDR firmware blocks successfully:

```text
firmware copy request accepted: 701694 firmware bytes, flags=0x80000004 selected_block=4294967295
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80000004
firmware_copy_last_block: module=0 block=18 type=5 offset=0x00080000 size=256
shim_reset_status: 0x00000000
shim_reset_csr: before=0x0000790001e40006 asserted=0x0000790001e40007 released=0x0000790001e40006
firmware_copy_totals: iram=0 dram=0 ddr=465330
firmware_copy_extents: iram_end=0x00000000 dram_end=0x00000000 ddr_end=0x00080100
```

This confirms that the separate DDR/IMR resource is writable after the SHIM
reset sequence. The next escalation is `reset+all`, which performs the full
firmware copy in firmware-table order while still leaving DSP start disabled.

### Attempt 8 result: reset-first full firmware copy succeeded

`reset+all` performed the full firmware copy in firmware-table order:

```text
firmware copy request accepted: 701694 firmware bytes, flags=0x80000007 selected_block=4294967295
firmware_copy_status: 0x00000000
firmware_copy_flags: 0x80000007
firmware_copy_last_block: module=0 block=18 type=5 offset=0x00080000 size=256
shim_reset_status: 0x00000000
shim_reset_csr: before=0x0000790001e40006 asserted=0x0000790001e40007 released=0x0000790001e40006
firmware_copy_totals: iram=75152 dram=159472 ddr=465330
firmware_copy_extents: iram_end=0x0001290c dram_end=0x00026f00 ddr_end=0x00080100
```

Conclusion:

```text
The firmware copy path is viable on Haiku.
The mandatory precondition is the Linux SHIM reset-before-copy sequence.
The next high-risk operation is DSP start, not memory copying.
```

The next driver revision should add an explicit start-after-copy flag. It
should record CSR before/asserted/released values and then snapshot the SHIM
IPC registers after a short wait. Do not wire this into ordinary reads.

### Attempt 9 plan: reset, full copy, DCCM config, start

The next revision adds a `START_AFTER` request flag. The intended helper mode
is:

```text
reset+all+start
```

The driver sequence is:

```text
1. SHIM reset-before-copy.
2. Full firmware copy.
3. Write DCCM config:
   DRAM + 0x0 = 0xc0000000
   DRAM + 0x4 = 0x00000001
4. Apply Linux's start sequence:
   csr |= 0x7
   csr |= XT_SNOOP
   csr &= ~(RESET | RUNSTALL)
5. Wait briefly and snapshot CSR, IPCX, IPCD, ISRX, and ISRD.
```

This is the first attempt that releases the DSP from run-stall. It may fail
because IPC/interrupt handling is not implemented yet, but it should tell us
whether the firmware can at least be started without locking the host.

### Attempt 9 result: DSP start survived, no IPC observed yet

`reset+all+start` copied the full firmware, wrote DCCM config, and released the
DSP from run-stall without locking the host:

```text
firmware copy request accepted: 701694 firmware bytes, flags=0xc0000007 selected_block=4294967295
firmware_copy_status: 0x00000000
firmware_copy_flags: 0xc0000007
dccm_config_status: 0x00000000
dccm_config: ddr_base=0xc0000000 feature=0x00000001
shim_start_status: 0x00000000
shim_start_csr: before=0x0000790001e40006 asserted=0x0000790001e40007 started=0x0000790001e4080a
shim_start_ipc: ipcx=0x0000000000000000 ipcd=0x0000000000000000 isrx=0x0000000000000000 isrd=0x0000000000000000
firmware_copy_totals: iram=75152 dram=159472 ddr=465330
```

This confirms that releasing the DSP does not immediately hard lock the host.
The missing piece is firmware IPC observation.

Linux initializes `IMRX` to `0xFFFF0038` during SST context setup before
requesting firmware. The next revision should mirror that mask value before
start and poll IPCD/ISRX for the full Linux timeout window instead of only a
short 100 ms snapshot.

### Attempt 10 plan: start with Linux IMRX setup and longer poll

The next revision writes:

```text
SHIM IMRX = 0x00000000ffff0038
```

before releasing run-stall. After start it polls CSR, IPCX, IPCD, ISRX, and
ISRD for up to 1 second, stopping early if any IPC/status register becomes
non-zero.

### Attempt 10 result: no IPC with incorrect DCCM DDR base

The IMRX setup and 1-second poll worked mechanically:

```text
shim_start_imrx: before=0x0000000000000000 configured=0x00000000ffff0038
shim_start_ipc: ipcx=0x0000000000000000 ipcd=0x0000000000000000 isrx=0x0000000000000000 isrd=0x0000000000000000 polls=100
```

However, this run still wrote:

```text
dccm_config: ddr_base=0xc0000000 feature=0x00000001
```

That appears to be wrong. Linux's `sst_dccm_config_write()` receives
`ctx->ddr_base`, which is the physical DDR/IMR resource base, not the DSP
virtual base. On Terra the ACPI DDR resource base is:

```text
0x20000000
```

The next run should write `0x20000000` to DCCM offset `0x0`, keep
`IMRX = 0xFFFF0038`, and poll IPC again.

### Attempt 11 result: physical DCCM DDR base still no IPC

After correcting DCCM offset `0x0` to the physical DDR base, the firmware still
did not raise visible IPC within the 1-second poll:

```text
dccm_config: ddr_base=0x20000000 feature=0x00000001
shim_start_imrx: before=0x0000000000000000 configured=0x00000000ffff0038
shim_start_ipc: ipcx=0x0000000000000000 ipcd=0x0000000000000000 isrx=0x0000000000000000 isrd=0x0000000000000000 polls=100
```

The next revision changes firmware memory copying from generic `memcpy()` to
explicit 32-bit stores, matching Linux's `__iowrite32_copy()` path more
closely.

### Attempt 12 result: 32-bit firmware copy produced firmware init IPC

With explicit 32-bit firmware writes, the firmware raised an IPC immediately:

```text
dccm_config: ddr_base=0x20000000 feature=0x00000001
shim_start_imrx: before=0x0000000000000000 configured=0x00000000ffff0038
shim_start_ipc: ipcx=0x0000000000000000 ipcd=0xa000030100000026 isrx=0x0000000000000002 isrd=0x0000000000000000 polls=1
```

`IPCD=0xa000030100000026` decodes as:

```text
busy: 1
large: 1
msg_id: 0x01
payload length: 0x26
```

For Merrifield/Baytrail-style IPC, message ID `0x01` is firmware init complete.
Linux reads large firmware-to-host messages from mailbox receive offset
`0x400`. The next revision should snapshot `MBOX + 0x400` after start.

### Attempt 13 warning: automatic `MBOX + 0x400` snapshot held back

The first driver revision that added `lpe_mbox_recv_snapshot` did not come
back on telnet/FTP after reboot. It is not yet clear whether the machine hung
or Wi-Fi failed to reconnect, but the local tree has been rolled back so
ordinary diagnostic reads only snapshot the known-safe mailbox base again.

Next mailbox inspection should be a controlled helper or selected operation,
not an automatic part of every `/dev/audio/terra_sound/0` read.

### Attempt 14 plan: controlled receive mailbox snapshot

The next revision snapshots `MBOX + 0x400` only inside the explicit
`reset+all+start` path and only after `IPCD` becomes non-zero. Ordinary
diagnostic reads continue to avoid the receive mailbox offset.

### Attempt 14 correction: receive offset is mailbox-relative

The first controlled snapshot returned all `ffffffff` values, but that was a
driver bug: it added `0x400` to the SHIM mapping. Linux's `mbox_recv_off` is
relative to the mailbox mapping, and `sst_acpi.c` gives:

```text
mbox_offset = 0x144000
mbox_recv_off = 0x400
```

The corrected read maps:

```text
LPE base + 0x144000 + 0x400
```

and records `mbox_recv_status` separately.

### Attempt 14 result: firmware init payload captured

The corrected mailbox receive mapping succeeded:

```text
mbox_recv_status: 0x00000000
mbox_recv_words: 00000000 00000001 010b0202 2079614d 32203033 00363130 00000000 323a3631
```

This matches Linux's firmware-init payload layout:

```text
result: 0
fw_version bytes: 01 00 00 00
build date/time payload follows
```

The next step mirrors Linux's `intel_sst_clear_intr_mrfld()`:

```text
1. write one to ISRX.busy_interrupt
2. clear IPCD.busy
3. set IPCD.done
4. set IPCD low payload to IPC_ACK_SUCCESS
5. unmask IMRX.busy_interrupt
```

### Attempt 15 result: firmware init IPC acknowledged

The ACK sequence survived and cleared the firmware init interrupt:

```text
ipc_ack_status: 0x00000000
ipc_ack: isrx=0x0000000000000002 ipcd=0x6000030100000000 imrx=0x00000000ffff0038
ipc_post_ack: isrx=0x0000000000000000 ipcd=0x2000030100000000
```

This matches the Linux acknowledgement model:

```text
busy cleared
done set
ACK success in low payload
ISRX busy interrupt cleared
```

At this point the Haiku driver has enough working pieces to say the SST
firmware is loaded, started, and initialized. The next phase is not firmware
bring-up anymore; it is normal IPC command posting for stream allocation,
runtime parameters, SSP2 routing, and eventually PCM buffer exchange.

/* end of sst_loader_plan.md */
