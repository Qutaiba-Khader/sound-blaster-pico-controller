#!/usr/bin/env python3
"""Packs the two binaries. Usage: image.py boot.bin app.bin VERSION OUT_DIR

  sound-blaster-pico-controller-VERSION.uf2         bootloader + application, for the first time over USB
  sound-blaster-pico-controller-VERSION-update.bin  the application alone, for the page's "Firmware update"

The layout comes from core/image.h; the two must agree."""
import pathlib
import re
import struct
import sys
import zlib

boot, app, version, out = pathlib.Path(sys.argv[1]).read_bytes(), pathlib.Path(sys.argv[2]).read_bytes(), sys.argv[3], pathlib.Path(sys.argv[4])
text = (pathlib.Path(__file__).parent.parent / "core/image.h").read_text()
C = {k: int(v, 0) for k, v in re.findall(r"#define (IMG_\w+) (0x[0-9a-fA-F]+|\d+)u?\b", text)}

if len(boot) > C["IMG_BOOT_SIZE"]:
    sys.exit(f"the bootloader is too big: {len(boot)} bytes")
if len(app) > C["IMG_SLOT_SIZE"]:
    sys.exit(f"the application is too big: {len(app)} bytes")
body = app[C["IMG_HEADER"]:]
body += b"\xff" * (-len(body) % 4)
stack, entry = struct.unpack("<II", body[:8])
if stack >> 20 != 0x200 or not 0x10000000 + C["IMG_APP"] < entry < 0x10000000 + C["IMG_APP"] + C["IMG_SLOT_SIZE"]:
    sys.exit(f"no vector table behind the header: {stack:#x} {entry:#x}")
head = struct.pack("<IIII32s", C["IMG_MAGIC"], C["IMG_BOARD"], len(body), zlib.crc32(body), version.encode()[:31])
head += struct.pack("<I", zlib.crc32(head))
image = head.ljust(C["IMG_HEADER"], b"\0") + body

name = f"sound-blaster-pico-controller-{version}"
(out / f"{name}-update.bin").write_bytes(image)

# The RP2040's boot ROM mishandles sectors that are only partly written unless they come last (erratum E14): write whole
# sectors only. The state sectors are emptied, or the bootloader might bring an old update back over this installation.
pages = []
for base, data in ((0, boot), (C["IMG_APP"], image), (C["IMG_STATE"], b"\xff" * 8192)):
    data += b"\xff" * (-len(data) % 4096)
    pages += [(0x10000000 + base + i, data[i:i + 256]) for i in range(0, len(data), 256)]
uf2 = b""
for i, (at, data) in enumerate(pages):
    uf2 += struct.pack("<8I", 0x0A324655, 0x9E5D5157, 0x2000, at, 256, i, len(pages), 0xE48BFF56) + data.ljust(476, b"\0") + struct.pack("<I", 0x0AB16F30)
(out / f"{name}.uf2").write_bytes(uf2)
print(f"{name}: bootloader {len(boot)} bytes, application {len(image)} of {C['IMG_SLOT_SIZE']} bytes")
