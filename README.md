# Haiku Terra Sound

This repository is for bringing up sound on the Asus C202S Chromebook
family, also known in ChromeOS as Terra.

This repository keeps only the sound bring-up notes, upstream audio
references, and Haiku source checkout needed to build a Haiku audio driver.

## Current Hardware Evidence

The Haiku target at `192.168.250.3` currently reports:

```text
vendor 8086, device 2284
Atom/Celeron/Pentium Processor x5-E8000/J3xxx/N3xxx Series High Definition Audio Controller
```

The internal codec is now confirmed through Haiku's ACPI namespace:

```text
\_SB.PCI0.I2C5.RTEK._STA: 0x0000000f
\_SB.PCI0.LPEA._STA: 0x0000000f
```

That confirms the Realtek `10EC5650` codec on `I2C5` and Intel `808622A8`
LPE audio engine are visible and enabled.

The board lead from the previous notes is `GOOGLE-Terra-1.0` with an ALSA card
name of `chtrt5650`. Upstream Linux and ChromeOS source point at the
Cherry Trail/Braswell RT5645/RT5650 machine driver:

```text
sound/soc/intel/boards/cht_bsw_rt5645.c
```

For Terra, the important codec ACPI HID is expected to be:

```text
10EC5650
```

That maps to the RT5650 path and the ALSA card name:

```text
chtrt5650
```

## Repository Layout

```text
docs/
    Sound bring-up notes and hardware observations.

third_party/linux_audio/
    Small upstream Linux and ChromeOS audio source snapshot used as reference.

third_party/upstream/haiku/
    Local Haiku source checkout used for driver integration.

scripts/
    Generic source checkout helper scripts.
```

## Current Driver Direction

There are two separate audio questions on this machine:

1. The PCI audio controller at `8086:2284`.
2. The internal codec and board routing, likely RT5650 on the Intel SST/I2S
   path used by `cht-bsw-rt5645`.

Haiku already has an HDA driver, but the internal Chromebook speakers and
headset path are probably not a plain desktop HDA codec path. The first real
driver milestone is therefore a probe driver that confirms the controller,
ACPI IDs, and codec/routing evidence before attempting playback.

## Target Access

The Haiku machine is reachable at:

```text
host: 192.168.250.3
user: user
password: reddie
services: telnet, ftp
```

On this Windows host, `plink` is available and should be used for telnet
automation.

/* end of README.md */
