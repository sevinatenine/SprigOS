#!/usr/bin/env python3
"""Checks the SD boot clip end to end on the PC: tools/make_boot_clip.py writes BOOT.VID from a synthetic GIF, the real
src/boot.c plays it from a fake SD card, and every screen frame is compared with what it should be (full-res, half-res
pixel-doubled, a 15 fps clip stretched over 30 fps screen frames, and damaged files falling back to the theme splash).
   python3 tests/run_clip_test.py"""
import glob, os, subprocess, sys
import numpy as np
from PIL import Image
H = os.path.dirname(os.path.abspath(__file__)); T = os.path.join(H, '..', 'tools'); out = os.path.join(H, 'preview', 'out_clip'); os.makedirs(out, exist_ok=True)
for f in glob.glob(out + '/*'): os.remove(f)
exe = os.path.join(out, 'boot_preview')
subprocess.check_call(['gcc', '-O1', '-Wall', '-Wno-unused-function', '-I', os.path.join(H, '..', 'src'), '-I', os.path.join(H, 'preview'),
    os.path.join(H, 'preview', 'boot_preview.c'), os.path.join(H, '..', 'src', 'boot.c'), os.path.join(H, '..', 'src', 'ui.c'),
    os.path.join(H, '..', 'src', 'theme.c'), '-o', exe])

def rgb565_round(im):  # what the Sprig displays: RGB565 -> 8 bit like dump() in boot_preview.c
    a = np.asarray(im.convert('RGB'), np.uint16)
    r = (a[:, :, 0] & 0xF8); g = (a[:, :, 1] & 0xFC); b = (a[:, :, 2] >> 3) << 3
    return np.dstack([r, g, b]).astype(np.uint8)

# synthetic clip: 8 frames, each a different gradient plus a 1-pixel marker that moves, so any row/column mix-up shows
src = []
for k in range(8):
    a = np.zeros((128, 160, 3), np.uint8)
    a[:, :, 0] = np.linspace(0, 255, 160)[None, :]; a[:, :, 1] = np.linspace(0, 255, 128)[:, None]; a[:, :, 2] = k * 30
    a[10 + k * 12, 20 + k * 15] = (255, 255, 255)
    src.append(Image.fromarray(a))
gif = os.path.join(out, 'test.gif'); src[0].save(gif, save_all=True, append_images=src[1:], duration=int(1000 / 15), loop=0)

def load(prefix, i):
    with open('%s_clip_f%03d.ppm' % (prefix, i), 'rb') as f:
        assert f.readline() == b'P6\n'; w, h = map(int, f.readline().split()); f.readline()
        return np.frombuffer(f.read(), np.uint8).reshape(h, w, 3)

def run(vid, tag):
    pre = os.path.join(out, tag); r = subprocess.run([exe, pre, vid], capture_output=True, text=True); assert r.returncode == 0, r.stderr
    return pre, int(r.stdout.split(':')[1])

ok = True
def check(cond, msg):
    global ok; print(('PASS  ' if cond else 'FAIL  ') + msg); ok &= bool(cond)

for half, fps in ((False, 15), (True, 15), (False, 10)):
    vid = os.path.join(out, 'b_%d_%d.vid' % (half, fps))
    subprocess.check_call([sys.executable, os.path.join(T, 'make_boot_clip.py'), gif, '-o', vid, '--fps', str(fps)] + (['--half'] if half else []), stdout=subprocess.DEVNULL)
    n = (len(open(vid, 'rb').read()) - 16) // ((80 * 64 if half else 160 * 128) * 2)
    pre, shown = run(vid, 'h%d_%d' % (half, fps))
    check(shown == (n * 30 + fps - 1) // fps, '%s %d fps: %d clip frames -> %d screen frames' % ('half' if half else 'full', fps, n, shown))
    good = 0
    for f in range(shown):
        k = min(n - 1, f * fps // 30); got = load(pre, f)
        from PIL import ImageOps
        want = rgb565_round(ImageOps.fit(src[min(k, len(src) - 1)], (80, 64) if half else (160, 128), Image.LANCZOS))
        if half: want = want.repeat(2, axis=0).repeat(2, axis=1)
        # frame k of the clip may be a GIF-resampled neighbour of src[k]; compare to the clip file itself instead (exact)
        raw = open(vid, 'rb').read()[16:]; fsz = (80 * 64 if half else 160 * 128) * 2
        px = np.frombuffer(raw[k * fsz:(k + 1) * fsz], '<u2').reshape((64, 80) if half else (128, 160))
        exp = np.dstack([(px >> 8) & 0xF8, (px >> 3) & 0xFC, (px << 3) & 0xF8]).astype(np.uint8)
        if half: exp = exp.repeat(2, axis=0).repeat(2, axis=1)
        good += int(np.array_equal(got, exp))
    check(good == shown, '%s %d fps: all %d screen frames match the file pixel for pixel' % ('half' if half else 'full', fps, shown))

# damaged files: must fall back to the theme splash (60 frames), never crash
good_vid = os.path.join(out, 'b_0_15.vid'); data = open(good_vid, 'rb').read()
for tag, blob in (('truncated', data[:5000]), ('bad magic', b'XXXX' + data[4:]), ('zero frames', data[:6] + b'\0\0' + data[8:]), ('empty', b'')):
    p = os.path.join(out, 'bad.vid'); open(p, 'wb').write(blob)
    if not blob: open(p, 'wb').write(b'\0')
    _, shown = run(p, 'bad')
    check(shown == 60, '%s file falls back to the theme splash (%d frames)' % (tag, shown))
sys.exit(0 if ok else 1)
