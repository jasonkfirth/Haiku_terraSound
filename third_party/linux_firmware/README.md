# Linux Firmware References

This directory contains the Intel SST firmware blob needed by the Asus C202S
internal audio path.

The file was fetched from the upstream `linux-firmware` repository:

```text
https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware.git
```

Required Terra firmware:

```text
intel/fw_sst_22a8.bin
```

Linux selects this firmware for ACPI device `808622A8`, the Cherry Trail and
Braswell low-power audio engine used by the C202S.

`WHENCE` is included beside this README to preserve the upstream license and
provenance notes for the firmware collection.

/* end of README.md */
