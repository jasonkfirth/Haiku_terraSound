# Terra RT5650 I2C confirmation

This note records the first read-only confirmation that the Asus C202S
internal codec is reachable from Haiku.

## Result

The codec is visible through Haiku's raw I2C device:

```text
/dev/bus/i2c/1/bus_raw
```

The confirmed 7-bit codec address is:

```text
0x1a
```

The Realtek identification registers read:

```text
0xfd = 0x0000
0xfe = 0x10ec
0xff = 0x6419
```

Linux's `rt5645` codec driver accepts `0x6419` at register `0xff` as the
RT5650 device ID. That means the C202S audio codec is no longer inferred only
from ACPI. It has answered on the bus.

## Negative probes

The same probe returned no RT5650 response from:

```text
/dev/bus/i2c/0/bus_raw
/dev/bus/i2c/2/bus_raw
```

The same probe also returned no RT5650 response from addresses `0x1b`,
`0x1c`, or `0x1d` on the working bus.

## Driver implications

The internal speaker/headphone path is not handled by Haiku's HDA driver.
The machine exposes HDMI-style HDA pins, but the internal analog audio path is:

```text
Intel LPE/SST audio engine -> SSP2 -> Realtek RT5650 AIF1 -> HP/SPK outputs
```

The ChromeOS 3.18 machine driver for this generation uses:

```text
cpu_dai_name   = ssp2-port
codec_dai_name = rt5645-aif1
platform_name  = sst-mfld-platform
format         = DSP_B, inverted bit clock, normal frame clock
rate           = 48000 Hz
channels       = 2
sample format  = S24_LE on the SSP backend
TDM slots      = 4 slots, 24 bits
```

This means the Haiku driver needs more than codec I2C programming. It also
needs an Intel Atom SST/LPE transport layer for `808622A8` before application
audio can reach the codec.

## Probe utility

The current userland probe is:

```text
tools/haiku/terra_i2c_codec_probe.cpp
scripts/run_haiku_i2c_codec_probe.ps1
```

The probe is intentionally read-only. It does not reset the codec, change
power state, alter routing, or touch mixer state.

<!-- end of rt5650_i2c_confirmation.md -->
