#!/usr/bin/env python3
#
# Project: Haiku Terra Sound
# --------------------------
#
# File: analyze_sst_firmware.py
#
# Purpose:
#
#     Inspect Intel SST firmware images from the host side without touching
#     the Haiku target hardware.
#
# Responsibilities:
#
#     - validate the packed "$SST" firmware header
#     - print module and block layout
#     - summarize RAM target ranges and payload hashes
#     - classify known Terra DRAM fault windows against firmware blocks
#
# This file intentionally does NOT contain:
#
#     - Haiku kernel code
#     - MMIO access
#     - DSP reset/start sequencing
#     - firmware upload logic
#

import argparse
import collections
import hashlib
import math
import struct
from pathlib import Path

# ---------------------------------------------------------------------------
# Firmware layouts
# ---------------------------------------------------------------------------

FW_HEADER = struct.Struct("<4sIII4I")
MODULE_HEADER = struct.Struct("<4sIIII")
BLOCK_INFO = struct.Struct("<IIII")

RAM_NAMES = {
    1: "IRAM",
    2: "DRAM",
    5: "DDR",
    7: "CUSTOM_INFO",
}

RAM_LIMITS = {
    1: 0x00014000,
    2: 0x00028000,
    5: 0x00200000,
}

TERRA_DRAM_WINDOWS = (
    ("confirmed-1", 0x0000a120, 0x00001000),
    ("confirmed-2", 0x00016120, 0x00001000),
    ("predicted-3", 0x00022120, 0x00001000),
)


# ---------------------------------------------------------------------------
# Small helpers
# ---------------------------------------------------------------------------

def entropy(payload):
    if not payload:
        return 0.0

    counts = collections.Counter(payload)
    total = len(payload)
    return -sum((count / total) * math.log2(count / total)
                for count in counts.values())


def access_size(payload_size):
    return (payload_size + 3) & ~3


def overlaps(start, size, window_start, window_size):
    end = start + size
    window_end = window_start + window_size
    return start < window_end and window_start < end


def iter_blocks(data):
    if len(data) < FW_HEADER.size:
        raise ValueError("firmware header is truncated")

    signature, file_size, module_count, _file_format, *_reserved = \
        FW_HEADER.unpack_from(data, 0)

    if signature != b"$SST":
        raise ValueError("firmware signature is not $SST")

    if len(data) != file_size + FW_HEADER.size:
        raise ValueError("firmware size does not match SST header")

    cursor = FW_HEADER.size
    for module_index in range(module_count):
        module_start = cursor
        if module_start > len(data) - MODULE_HEADER.size:
            raise ValueError("module header extends beyond firmware")

        module_signature, module_size, block_count, module_type, entry = \
            MODULE_HEADER.unpack_from(data, module_start)
        module_payload = module_start + MODULE_HEADER.size
        module_end = module_payload + module_size
        if module_end > len(data):
            raise ValueError("module payload extends beyond firmware")

        yield {
            "kind": "module",
            "module_index": module_index,
            "file_offset": module_start,
            "signature": module_signature,
            "size": module_size,
            "blocks": block_count,
            "type": module_type,
            "entry": entry,
            "payload_start": module_payload,
            "payload_end": module_end,
        }

        block_cursor = module_payload
        for block_index in range(block_count):
            block_header = block_cursor
            if block_header > module_end - BLOCK_INFO.size:
                raise ValueError("block header extends beyond module")

            block_type, block_size, ram_offset, reserved_word = \
                BLOCK_INFO.unpack_from(data, block_header)
            payload_start = block_header + BLOCK_INFO.size
            payload_end = payload_start + block_size
            if payload_end > module_end:
                raise ValueError("block payload extends beyond module")

            payload = data[payload_start:payload_end]
            rounded_size = access_size(block_size)

            yield {
                "kind": "block",
                "module_index": module_index,
                "block_index": block_index,
                "type": block_type,
                "name": RAM_NAMES.get(block_type, "UNKNOWN"),
                "size": block_size,
                "ram_offset": ram_offset,
                "ram_end": ram_offset + block_size,
                "access_end": ram_offset + rounded_size,
                "file_payload": payload_start,
                "file_end": payload_end,
                "reserved": reserved_word,
                "sha256": hashlib.sha256(payload).hexdigest(),
                "first16": payload[:16].hex(),
                "nonzero": sum(1 for byte in payload if byte != 0),
                "entropy": entropy(payload),
            }

            block_cursor = payload_end

        if block_cursor != module_end:
            raise ValueError("module block walk did not end on module boundary")

        cursor = module_end

    if cursor != len(data):
        raise ValueError("module walk did not end on firmware boundary")


# ---------------------------------------------------------------------------
# Report generation
# ---------------------------------------------------------------------------

def print_report(path):
    data = path.read_bytes()
    items = list(iter_blocks(data))
    signature, file_size, module_count, file_format, *reserved = \
        FW_HEADER.unpack_from(data, 0)

    print("# Intel SST firmware analysis")
    print()
    print(f"Path: `{path}`")
    print(f"Total bytes: `{len(data)}`")
    print(f"SHA-256: `{hashlib.sha256(data).hexdigest()}`")
    print(f"Signature: `{signature.decode('ascii', 'replace')}`")
    print(f"Header payload size: `{file_size}`")
    print(f"Module count: `{module_count}`")
    print(f"File format: `{file_format}`")
    print("Reserved words: " + ", ".join(f"`0x{word:08x}`"
        for word in reserved))
    print()

    blocks = []
    for item in items:
        if item["kind"] == "module":
            print("## Module")
            print()
            print(f"Module index: `{item['module_index']}`")
            print(f"File offset: `0x{item['file_offset']:06x}`")
            print(f"Signature: `{item['signature'].decode('ascii', 'replace')}`")
            print(f"Payload size: `{item['size']}`")
            print(f"Blocks: `{item['blocks']}`")
            print(f"Type: `{item['type']}`")
            print(f"Entry point: `0x{item['entry']:08x}`")
            print()
            continue

        blocks.append(item)

    print("## Block table")
    print()
    print("| block | type | size | RAM range | access end | "
          "file payload | nonzero | sha256 prefix |")
    print("| ---: | --- | ---: | --- | --- | --- | ---: | --- |")
    for block in blocks:
        print("| "
            f"{block['block_index']} | "
            f"{block['type']} {block['name']} | "
            f"{block['size']} | "
            f"`0x{block['ram_offset']:08x}`..`0x{block['ram_end'] - 1:08x}` | "
            f"`0x{block['access_end']:08x}` | "
            f"`0x{block['file_payload']:06x}`..`0x{block['file_end'] - 1:06x}` | "
            f"{block['nonzero']} | "
            f"`{block['sha256'][:16]}` |")
    print()

    print("## Totals")
    print()
    for block_type in sorted({block["type"] for block in blocks}):
        subset = [block for block in blocks if block["type"] == block_type]
        total = sum(block["size"] for block in subset)
        extent = max(block["ram_end"] for block in subset)
        print(f"- `{RAM_NAMES.get(block_type, 'UNKNOWN')}`: "
            f"{len(subset)} blocks, {total} bytes, extent `0x{extent:08x}`")
    print()

    print("## Terra DRAM fault-window correlation")
    print()
    dram_blocks = [block for block in blocks if block["type"] == 2]
    for label, start, size in TERRA_DRAM_WINDOWS:
        hits = [block for block in dram_blocks
            if overlaps(block["ram_offset"], block["access_end"]
                - block["ram_offset"], start, size)]
        hit_text = ", ".join(f"block {block['block_index']}"
            for block in hits) or "none"
        print(f"- `{label}`: `0x{start:08x}`.."
            f"`0x{start + size - 1:08x}` hits {hit_text}")
    print()


def main():
    parser = argparse.ArgumentParser(
        description="Analyze Intel SST firmware block layout.")
    parser.add_argument("firmware", nargs="?", default=(
        "third_party/linux_firmware/intel/fw_sst_22a8.bin"))
    args = parser.parse_args()

    print_report(Path(args.firmware))


if __name__ == "__main__":
    main()


# end of analyze_sst_firmware.py
