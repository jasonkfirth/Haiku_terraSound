# Linux Firmware References

The Asus C202S internal audio path needs an Intel SST firmware blob. Obtain
the blob separately and place it at the local path below before packaging.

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

The upstream [WHENCE entry](https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware.git/+/refs/tags/20250211/WHENCE)
records the firmware provenance and identifies the Intel license.

`LICENCE.fw_sst_0f28` is the original Intel license named by WHENCE for this
image. It was retrieved from the upstream `20250211` tag and verified against
git blob `247e35f3a2c204ee6d5f1ed3f103ad25ec187152`. The R91 source package
includes that license beside the unchanged firmware. Firmware SHA-256:

```text
5f79292e95e16f3cd708dbab0317951d17728cdeadaf3317f05003bd115213ee
```

License source:
[linux-firmware, 20250211](https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware.git/+/refs/tags/20250211/LICENCE.fw_sst_0f28).

/* end of README.md */
