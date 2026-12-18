# Terra SST/LPE Attach-Only Target Runbook

## Purpose

This runbook controls target deployment of build
`2026-07-22-lpe-acpi-owner-5`. It preserves KDL evidence before changing the
installed driver and keeps every mutating step separate.

## Safety rules

- Use Telnet at `192.168.250.182` with a process-only
  `HAIKU_TELNET_PASSWORD` value. Do not place the password in a script or
  transcript.
- Run `Capture` before `Stage` or `Install`.
- Do not run reset, map-only, firmware-copy, DSP-start, or playback commands.
- `Build` must report `TERRA_BUILD_COMPLETE`, the expected build tag, an
  `_KERNEL_` dependency, and SHA-256 hashes.
- `Install` does not reboot automatically.
- `Verify` reads stored driver state and runs only `validate-firmware`, which
  parses the image without touching SST hardware.

## Phase order

Run each phase separately through `scripts/haiku_lpe_owner_workflow.ps1`:

1. `Capture`
2. `Stage`
3. `Build`
4. Review the captured KDL and build transcript.
5. `Install`
6. `Reboot`
7. `Verify`

Each phase writes its transcript and downloaded evidence under
`out/haiku-lpe-owner5/`.

## Expected verification

The first successful report must show:

```text
driver_build_tag: 2026-07-22-lpe-acpi-owner-5
lpe_acpi_owner: attached
lpe_acpi_lpe_resource: base=0x0000000091000000 size=0x0000000000200000
lpe_acpi_config_resource: base=0x000000009131e000 size=0x0000000000001000
lpe_acpi_firmware_resource: base=0x0000000020000000 size=0x0000000000200000
lpe_acpi_ipc_irq: 29
```

The verify phase must end with `TERRA_VERIFY_COMPLETE`. Any different resource
layout is a stop condition, not a reason to relax the checks.

## Recovery

Installation backups are stored under:

```text
/boot/home/terra_sound_stage_20260722_lpe_owner5/backups
```

The install phase prints the exact backup directory and hashes. If the new
driver does not publish after reboot, restore the most recent owner, codec,
and driver-bin backups from that directory while booted with the driver
disabled or from a known-good recovery boot.

## Verified result

The July 22 target run completed `TERRA_VERIFY_COMPLETE` after a clean boot.
Both device-manager modules attached, `/dev/audio/terra_sound/legacy`
returned the stored ACPI snapshot, the RT5650 codec node confirmed IDs
`0x10ec` and `0x6419`, and parser-only firmware validation accepted the
701,694-byte image.

The two earlier KDL entries were:

```text
acquire_spinlock: attempt to acquire lock ... with interrupts enabled
release_spinlock: attempt to release lock ... with interrupts enabled
```

Both came from `set_resource_snapshot()`. The fix disables interrupts around
the seqlock writer critical section and restores the prior interrupt state
after releasing it.

/* end of haiku_lpe_owner_runbook.md */
