#!/usr/bin/env python3
"""Make a short custom boot clip for SprigOS.

  python3 tools/make_boot_clip.py intro.gif                 -> BOOT.VID
  python3 tools/make_boot_clip.py intro.mp4 --fps 15 --seconds 3 --half
  python3 tools/make_boot_clip.py frames_folder/            (PNG/JPG files, played in name order)

Copy BOOT.VID to the ROOT of the SD card, then SETTINGS > BOOT SCREEN > SD CLIP (L previews it, any button skips it).
If BOOT.VID is missing or damaged the Sprig falls back to BOOT.RAW (SD IMAGE), then to the theme splash.

Format (16-byte header + raw RGB565 frames):  "SPBV", version 1, mode, frames (u16), fps, 7 reserved bytes.
  mode 0 = 160x128 frames (40 KB each)        mode 1 (--half) = 80x64 frames shown pixel-doubled (10 KB each, reads 4x faster)
Pictures are cropped to fill the screen.  Needs Pillow; video files (mp4, mov, webm ...) also need ffmpeg on your PATH.
Limits: fps 1..30, at most 600 frames (--seconds caps the length, default 3)."""
import argparse, glob, os, shutil, struct, subprocess, sys, tempfile
from PIL import Image, ImageOps, ImageSequence

IMG = ('.png', '.jpg', '.jpeg', '.bmp', '.webp')

def frames_from(path, fps, seconds, tmp):
    """returns a list of PIL images, already limited to fps * seconds"""
    limit = max(1, int(fps * seconds))
    if os.path.isdir(path):
        files = sorted(f for f in glob.glob(os.path.join(path, '*')) if f.lower().endswith(IMG))
        if not files: sys.exit('no pictures (png/jpg/bmp/webp) in ' + path)
        return [Image.open(f).convert('RGB') for f in files[:limit]]
    ext = os.path.splitext(path)[1].lower()
    if ext == '.gif':
        im = Image.open(path); out = []; t = 0.0; nxt = 0.0; step = 1.0 / fps
        for fr in ImageSequence.Iterator(im):   # resample the GIF's own timing to the requested fps
            d = fr.info.get('duration', 100) / 1000.0 or 0.1
            while nxt < t + d and len(out) < limit:
                out.append(fr.convert('RGB')); nxt += step
            t += d
            if len(out) >= limit: break
        return out
    if ext in IMG: return [Image.open(path).convert('RGB')]
    if not shutil.which('ffmpeg'): sys.exit('video input needs ffmpeg (https://ffmpeg.org) on your PATH, or give a GIF / a folder of pictures')
    subprocess.check_call(['ffmpeg', '-v', 'error', '-i', path, '-t', str(seconds), '-vf', 'fps=%d' % fps, os.path.join(tmp, 'f%04d.png')])
    files = sorted(glob.glob(os.path.join(tmp, 'f*.png')))
    return [Image.open(f).convert('RGB') for f in files[:limit]]

def rgb565(im):
    a = im.tobytes(); out = bytearray()
    for i in range(0, len(a), 3):
        out += struct.pack('<H', ((a[i] & 0xF8) << 8) | ((a[i + 1] & 0xFC) << 3) | (a[i + 2] >> 3))
    return out

def main():
    ap = argparse.ArgumentParser(description='make BOOT.VID, a short boot clip for SprigOS')
    ap.add_argument('input', help='GIF, video, a single picture, or a folder of pictures')
    ap.add_argument('-o', '--out', default='BOOT.VID')
    ap.add_argument('--fps', type=int, default=12, help='frames per second, 1..30 (default 12)')
    ap.add_argument('--seconds', type=float, default=3.0, help='maximum length (default 3)')
    ap.add_argument('--half', action='store_true', help='80x64 frames pixel-doubled: 4x smaller, reads faster, chunkier picture')
    a = ap.parse_args()
    if not 1 <= a.fps <= 30: sys.exit('--fps must be 1..30')
    tmp = tempfile.mkdtemp()
    try:
        frames = frames_from(a.input, a.fps, a.seconds, tmp)
    finally:
        pass
    frames = frames[:600]
    if not frames: sys.exit('no frames found in ' + a.input)
    size = (80, 64) if a.half else (160, 128)
    body = bytearray()
    for im in frames: body += rgb565(ImageOps.fit(im, size, Image.LANCZOS))
    hdr = b'SPBV' + struct.pack('<BBHB', 1, 1 if a.half else 0, len(frames), a.fps) + bytes(7)
    assert len(hdr) == 16
    open(a.out, 'wb').write(hdr + body)
    shutil.rmtree(tmp, ignore_errors=True)
    print('wrote %s: %d frames at %d fps (%.1f s), %s, %d KB' % (a.out, len(frames), a.fps, len(frames) / a.fps, 'half-res' if a.half else 'full-res', (len(hdr) + len(body)) // 1024))
    print('copy it to the root of the SD card, then SETTINGS > BOOT SCREEN > SD CLIP')

if __name__ == '__main__':
    main()
