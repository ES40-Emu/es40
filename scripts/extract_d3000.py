#!/usr/bin/env python3
# This script is used to extract DEC 3000 firmware from the official
# update files. It has been tested on the V7.0 and V3.3 firmware
# files, named:
# 
#     M300_V3_3.EXE (from dec-osf1-2.0b_firmware-v2.8_cd.iso)
#     M300_V7_0.EXE (found everywhere)
#
# To extract the files, run:
# 
#     python3 ./extract_d3000.py firmware-update-file.exe
#

import sys
import struct
import hashlib
from pathlib import Path

ROM_SIZE = 256 * 1024
HEADER_SIZE = 0x40
SIGNATURE = b"\x55\x00\xaa\xff"


def firmware_checksum(data):
    checksum = 0

    for byte in data:
        checksum = ((checksum << 1) |
                    (checksum >> 7)) & 0xFF
        checksum = (checksum + byte) & 0xFF

    return checksum


def extract(filename):
    data = Path(filename).read_bytes()

    print(f"\nProcessing {filename}")
    print(f"File size: {len(data)} bytes\n")

    count = 0
    pos = 0

    while True:
        pos = data.find(SIGNATURE, pos)

        if pos < 0:
            break

        offset = pos - 4
        pos += 4

        if offset < 0:
            continue

        if offset + HEADER_SIZE > len(data):
            continue

        header = data[offset:offset + HEADER_SIZE]

        if header[0x20:0x24] != b"ALPH":
            continue

        try:
            module = header[0x18:0x20].decode("ascii").strip()
            version = header[0x08:0x10].decode("ascii").strip()
        except UnicodeDecodeError:
            continue

        if not module.endswith(("_SYS", "_IO")):
            continue

        if not all(c.isalnum() or c == "_" for c in module):
            continue

        length = struct.unpack_from("<I", header, 0x2C)[0]
        revision = struct.unpack_from("<I", header, 0x3C)[0]

        total = HEADER_SIZE + length
        end = offset + total

        if length == 0 or total >= ROM_SIZE:
            continue

        if end > len(data):
            continue

        # Extract header and firmware payload.
        payload = data[offset:end]

        # Calculate the DEC firmware checksum.
        checksum = firmware_checksum(payload)

        # Reconstruct the physical flash image.
        rom = bytearray(b"\xff" * ROM_SIZE)
        rom[:total] = payload
        rom[-1] = checksum

        prefix = "I" if module.endswith("_IO") else "S"

        output = f"{module}-{prefix}{revision:X}.rom"

        Path(output).write_bytes(rom)

        print(output)
        print(f"  Version:  {version}")
        print(f"  Offset:   0x{offset:08X}")
        print(f"  End:      0x{end:08X}")
        print(f"  Payload:  {length} bytes")
        print(f"  Revision: 0x{revision:04X}")
        print(f"  ROM size: {len(rom)} bytes")
        print(f"  Checksum: 0x{checksum:02X}")
        print(f"  SHA256:   {hashlib.sha256(rom).hexdigest()}")
        print()

        count += 1

    print(f"Extracted {count} ROM image(s).")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(f"Usage: {sys.argv[0]} firmware.exe [...]")
        sys.exit(1)

    for filename in sys.argv[1:]:
        extract(filename)

