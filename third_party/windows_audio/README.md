# Windows audio references

This directory is reserved for Windows audio driver packages or extracted INF
metadata used as low-trust reference material for Terra sound bring-up.

Rules:

- Keep original packages and extracted text separate from Haiku driver code.
- Do not execute Windows driver binaries on the Haiku target.
- Do not port proprietary binary code.
- Prefer INF hardware IDs, firmware filenames, service names, and topology
  names over any inferred behavior.
- Accept a Windows hint only when it matches the C202S hardware IDs or agrees
  with Linux/ChromeOS evidence.

Current lookup note:

- CoolStar `csaudiosstcatpt` exposes public installer metadata for related
  Chromebook SST audio.
- The inspected INF claims `ACPI\INT3438`, service `CsAudioSSTCatPt`, and
  firmware `IntcSST2.bin`.
- That package is useful background but is not yet a confirmed match for
  Terra's `ACPI\808622A8` LPE audio path.

/* end of README.md */
