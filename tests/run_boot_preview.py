#!/usr/bin/env python3
"""Renders every boot screen and every theme on the PC into tests/preview/out/sheet.png (needs gcc + Pillow).
   python3 tests/run_boot_preview.py"""
import glob, os, subprocess, sys
from PIL import Image
H = os.path.dirname(os.path.abspath(__file__)); out = os.path.join(H, 'preview', 'out'); os.makedirs(out, exist_ok=True)
for f in glob.glob(out + '/*'): os.remove(f)
exe = os.path.join(out, 'boot_preview')
subprocess.check_call(['gcc', '-O1', '-Wall', '-Wno-unused-function', '-I', os.path.join(H, '..', 'src'), '-I', os.path.join(H, 'preview'),
    os.path.join(H, 'preview', 'boot_preview.c'), os.path.join(H, '..', 'src', 'boot.c'), os.path.join(H, '..', 'src', 'ui.c'),
    os.path.join(H, '..', 'src', 'theme.c'), '-o', exe])
subprocess.check_call([exe, os.path.join(out, 'shot')])
def sheet(pattern, cols, name, scale=1):
    fs = sorted(glob.glob(os.path.join(out, pattern)))
    ims = [Image.open(f).convert('RGB') for f in fs]
    rows = (len(ims) + cols - 1) // cols
    S = Image.new('RGB', (cols * 164, rows * 132), (60, 60, 60))
    for i, im in enumerate(ims): S.paste(im, ((i % cols) * 164 + 2, (i // cols) * 132 + 2))
    S = S.resize((S.width * scale, S.height * scale), Image.NEAREST); S.save(os.path.join(out, name)); print(name, len(ims))
sheet('shot_b*.ppm', 4, 'boot_sheet.png'); sheet('shot_theme*.ppm', 4, 'theme_sheet.png')
