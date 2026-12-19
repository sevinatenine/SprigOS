#!/usr/bin/env python3
"""Make a custom boot picture for SprigOS:   python3 tools/make_boot_image.py picture.png
Writes BOOT.RAW (160x128, RGB565). Copy it to the ROOT of the SD card, then SETTINGS > BOOT SCREEN > SD IMAGE.
Needs Pillow (pip install pillow). The picture is cropped to fill 160x128."""
import struct, sys
from PIL import Image, ImageOps
if len(sys.argv) < 2: sys.exit(__doc__)
im = ImageOps.fit(Image.open(sys.argv[1]).convert('RGB'), (160, 128))
out = bytearray()
for r, g, b in im.getdata():
    out += struct.pack('<H', ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3))
open('BOOT.RAW', 'wb').write(out)
print('wrote BOOT.RAW', len(out), 'bytes')
