#!/usr/bin/env python3
"""Combine standard ESP32 Arduino flash images into one image for address 0x0."""
from pathlib import Path
import sys

if len(sys.argv) != 3:
    raise SystemExit("Usage: make_full_bin.py BUILD_DIR OUTPUT_DIR")

build = Path(sys.argv[1])
out = Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)

# Standard ESP32-WROOM-32 / PlatformIO Arduino flash offsets.
segments = [
    (0x1000, build / "bootloader.bin"),
    (0x8000, build / "partitions.bin"),
]

# Arduino's OTA data initialization image is normally installed at 0xE000.
# Locate it in the PlatformIO package tree, or in the build output if copied there.
boot_app0 = build / "boot_app0.bin"
if not boot_app0.exists():
    home = Path.home() / ".platformio"
    matches = list(home.glob("**/boot_app0.bin"))
    if matches:
        boot_app0 = matches[0]
if not boot_app0.exists():
    raise SystemExit("boot_app0.bin not found in PlatformIO installation")
segments.append((0xE000, boot_app0))
segments.append((0x10000, build / "firmware.bin"))

for offset, path in segments:
    if not path.is_file():
        raise SystemExit(f"Required file missing: {path}")

end = max(offset + path.stat().st_size for offset, path in segments)
image = bytearray(b"\xFF") * end
for offset, path in segments:
    data = path.read_bytes()
    image[offset:offset + len(data)] = data

full = out / "IR-REMOTE-full-0x0.bin"
full.write_bytes(image)
print(f"Created {full} ({len(image)} bytes); flash this single file at address 0x0")
