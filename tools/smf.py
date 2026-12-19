#!/usr/bin/env python3
"""smf.py - SprigOS media tool (needs python3, numpy and ffmpeg)

  convert  in.mp4|in.mp3 -o out.smf [options]   convert any ffmpeg-readable file to SMF1
  info     file.smf                             print what is inside
  preview  file.smf out.mp4                     decode an .smf back to mp4 to check the quality

Typical:
  python3 smf.py convert clip.mp4 -o clip.smf --fit-kb 300
  python3 smf.py convert song.mp3 -o song.smf
  then plug the Sprig in and drag the .smf files onto the SPRIG DRIVE (any folder). Copy them one at a time
  so each file is stored in one piece (the player needs that; the FILES info screen tells you if not).
"""
import argparse, os, struct, subprocess, sys, tempfile, wave
import numpy as np

DRIVE_SIZE = 0x140000  # the Sprig drive is the top 1.25 MB of flash
BLK_BYTES, BLK_SAMPLES = 256, 504
AUDIO_EXT = {".mp3", ".wav", ".flac", ".ogg", ".m4a", ".aac", ".opus", ".wma"}

STEP = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80,
        88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544,
        598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749,
        3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635,
        13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767]
INDEX = [-1, -1, -1, -1, 2, 4, 6, 8]
HDR_FMT = "<4s24s6I3H6B"  # 62 bytes + 66 pad = 128 (matches SmfHeader in smf.h)
HDR_SIZE = 128


# ------------------------------------------------------------------ audio (IMA ADPCM)
def adpcm_step(pred, idx, nib):
    step = STEP[idx]
    diff = step >> 3
    if nib & 1: diff += step >> 2
    if nib & 2: diff += step >> 1
    if nib & 4: diff += step
    if nib & 8: diff = -diff
    pred = max(-32768, min(32767, pred + diff))
    idx = max(0, min(88, idx + INDEX[nib & 7]))
    return pred, idx


def adpcm_encode(pcm):
    s = list(map(int, pcm))
    s += [0] * ((-len(s)) % BLK_SAMPLES)
    out = bytearray()
    pred = idx = 0
    for b in range(0, len(s), BLK_SAMPLES):
        out += struct.pack("<hBB", pred, idx, 0)
        nibs = []
        for x in s[b:b + BLK_SAMPLES]:
            step = STEP[idx]
            d = x - pred
            nib = 0
            if d < 0: nib = 8; d = -d
            if d >= step: nib |= 4; d -= step
            if d >= step >> 1: nib |= 2; d -= step >> 1
            if d >= step >> 2: nib |= 1
            pred, idx = adpcm_step(pred, idx, nib)
            nibs.append(nib)
        for i in range(0, BLK_SAMPLES, 2):
            out.append(nibs[i] | (nibs[i + 1] << 4))
    return bytes(out)


def adpcm_decode(blob, n):
    out = []
    for b in range(0, len(blob), BLK_BYTES):
        pred, idx, _ = struct.unpack_from("<hBB", blob, b)
        for i in range(BLK_SAMPLES):
            byte = blob[b + 4 + (i >> 1)]
            nib = (byte >> 4) if i & 1 else (byte & 15)
            pred, idx = adpcm_step(pred, idx, nib)
            out.append(pred)
    return np.array(out[:n], dtype=np.int16)


# ------------------------------------------------------------------ colour helpers
def rgb_to_565(rgb):
    rgb = rgb.astype(np.uint16)
    return ((rgb[..., 0] >> 3) << 11) | ((rgb[..., 1] >> 2) << 5) | (rgb[..., 2] >> 3)


def rgb565_to_rgb(p):
    p = p.astype(np.uint16)
    r, g, b = (p >> 11) & 31, (p >> 5) & 63, p & 31
    return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], -1).astype(np.float32)


def build_palette(frames, n=256):
    """k-means over a sample of all frames -> 256 RGB565 colours (full colour, no 16-colour limit)."""
    rng = np.random.default_rng(1)
    px = frames.reshape(-1, 3)
    take = min(len(px), 60000)
    samp = px[rng.choice(len(px), take, replace=False)].astype(np.float32)
    cen = samp[rng.choice(take, n, replace=take < n)].copy()
    for _ in range(12):
        a = ((cen ** 2).sum(1)[None, :] - 2 * samp @ cen.T).argmin(1)
        cnt = np.bincount(a, minlength=n)
        sums = np.stack([np.bincount(a, weights=samp[:, c], minlength=n) for c in range(3)], 1)
        ok = cnt > 0
        cen[ok] = sums[ok] / cnt[ok][:, None]
        cen[~ok] = samp[rng.choice(take, int((~ok).sum()))]
    pal565 = rgb_to_565(np.clip(cen + 0.5, 0, 255).astype(np.uint8))
    return pal565, rgb565_to_rgb(pal565)


def quantize(frames, pal_f):
    c2 = (pal_f ** 2).sum(1)
    out = np.empty(frames.shape[:3], np.uint8)
    for i, f in enumerate(frames):
        x = f.reshape(-1, 3).astype(np.float32)
        out[i] = (c2[None, :] - 2 * x @ pal_f.T).argmin(1).reshape(f.shape[:2])
    return out


# ------------------------------------------------------------------ video codec
def blockify(img):
    H, W = img.shape[:2]
    x = img.reshape(H // 4, 4, W // 4, 4, *img.shape[2:]).swapaxes(1, 2)
    return x.reshape((H // 4) * (W // 4), 16, *img.shape[2:])


def unblockify(blocks, H, W):
    x = blocks.reshape(H // 4, W // 4, 4, 4).swapaxes(1, 2)
    return x.reshape(H, W)


def nearest(x, pal, c2):
    return (c2[None, :] - 2 * x @ pal.T).argmin(1)


def encode_frame(cur_idx, prev_idx, pal, c2, q, key, motion=True, R=4):
    H, W = cur_idx.shape
    bh, bw = H // 4, W // 4
    nb = bh * bw
    ts, tf, tm = 6 * q, 12 * q, 8 * q  # error tolerances (mean squared error per pixel, 0..65025)
    cc = pal[cur_idx]
    Bc = blockify(cc)
    INF = np.float32(1e18)
    skip_err = np.full(nb, INF, np.float32)
    move_err = np.full(nb, INF, np.float32)
    move_vec = np.zeros((nb, 2), np.int8)

    if prev_idx is not None and not key:
        pc = pal[prev_idx]
        skip_err = ((cc - pc) ** 2).reshape(bh, 4, bw, 4, 3).mean(axis=(1, 3, 4)).reshape(nb)
        if motion and (skip_err > ts).any():
            pad = np.pad(pc, ((R, R), (R, R), (0, 0)), mode="edge")
            bxs = np.tile(np.arange(bw) * 4, bh)
            bys = np.repeat(np.arange(bh) * 4, bw)
            for dy in range(-R, R + 1):
                for dx in range(-R, R + 1):
                    if dx == 0 and dy == 0: continue
                    s = pad[R + dy:R + dy + H, R + dx:R + dx + W]
                    e = ((cc - s) ** 2).reshape(bh, 4, bw, 4, 3).mean(axis=(1, 3, 4)).reshape(nb)
                    valid = (bxs + dx >= 0) & (bxs + dx + 4 <= W) & (bys + dy >= 0) & (bys + dy + 4 <= H)
                    better = valid & (e < move_err)
                    move_err[better] = e[better]
                    move_vec[better] = (dx, dy)

    # FLAT candidate
    fi = nearest(Bc.mean(1), pal, c2)
    flat_err = ((Bc - pal[fi][:, None, :]) ** 2).mean(axis=(1, 2))

    # TWO-colour candidate
    luma = Bc @ np.array([.299, .587, .114], np.float32)
    hi = luma > luma.mean(1, keepdims=True)
    n1 = hi.sum(1)
    mf = hi[..., None].astype(np.float32)
    c1 = (Bc * mf).sum(1) / np.maximum(n1, 1)[:, None]
    c0 = (Bc * (1 - mf)).sum(1) / np.maximum(16 - n1, 1)[:, None]
    c1 = np.where((n1 == 0)[:, None], c0, c1)
    c0 = np.where((n1 == 16)[:, None], c1, c0)
    i0, i1 = nearest(c0, pal, c2), nearest(c1, pal, c2)
    d0 = ((Bc - pal[i0][:, None, :]) ** 2).sum(-1)
    d1 = ((Bc - pal[i1][:, None, :]) ** 2).sum(-1)
    sel1 = d1 < d0
    mask = (sel1 * (1 << np.arange(16))).sum(1)

    # mode decision, cheapest acceptable first: SKIP(0 B) < FLAT/MOVE(1 B) < TWO(4 B)
    mode = np.full(nb, 2, np.uint8)
    f_ok = flat_err <= tf
    m_ok = (move_err <= tm) if not key else np.zeros(nb, bool)
    mode[f_ok] = 1
    mode[m_ok & (~f_ok | (move_err < flat_err))] = 3
    if not key: mode[skip_err <= ts] = 0

    # what the decoder will end up with
    rb = np.zeros((nb, 16), np.uint8)
    t2 = mode == 2
    rb[t2] = np.where(sel1[t2], i1[t2][:, None], i0[t2][:, None])
    t1 = mode == 1
    rb[t1] = fi[t1][:, None]
    if prev_idx is not None:
        t0 = mode == 0
        rb[t0] = blockify(prev_idx)[t0]
        for b in np.nonzero(mode == 3)[0]:
            dx, dy = int(move_vec[b][0]), int(move_vec[b][1])
            by, bx = (b // bw) * 4 + dy, (b % bw) * 4 + dx
            rb[b] = prev_idx[by:by + 4, bx:bx + 4].reshape(16)
    recon = unblockify(rb, H, W)

    mpad = np.zeros(((nb + 3) // 4) * 4, np.uint8)
    mpad[:nb] = mode
    mstream = (mpad.reshape(-1, 4).astype(np.uint16) * np.array([1, 4, 16, 64])).sum(1).astype(np.uint8)
    pay = bytearray()
    for b in range(nb):
        md = mode[b]
        if md == 1: pay.append(int(fi[b]))
        elif md == 2: pay += bytes([int(i0[b]), int(i1[b]), int(mask[b]) & 255, int(mask[b]) >> 8])
        elif md == 3: pay.append((int(move_vec[b][0]) & 15) | ((int(move_vec[b][1]) & 15) << 4))
    return bytes(mstream) + bytes(pay), recon


def encode_video(idx_frames, pal, q, keyint, motion=True):
    c2 = (pal ** 2).sum(1)
    frames, keys, prev = [], [], None
    for i, f in enumerate(idx_frames):
        key = (i % keyint == 0)
        data, prev = encode_frame(f, prev, pal, c2, q, key, motion)
        frames.append(data); keys.append(key)
    return frames, keys


def fit_video(idx_frames, pal, budget, keyint, motion, q0=1.0):
    """Bisect the quality factor q (higher = smaller) until the video fits `budget` bytes."""
    n = len(idx_frames)
    lo, hi, best = 0.02, 64.0, None
    for it in range(7):
        q = (lo * hi) ** 0.5 if it else min(max(q0, lo), hi)
        frames, keys = encode_video(idx_frames, pal, q, keyint, motion)
        size = sum(map(len, frames)) + (n + 1) * 4
        print(f"  quality {q:6.2f} -> video {size / 1024:7.1f} KB", file=sys.stderr)
        if size <= budget:
            best = (q, frames, keys); hi = q
        else:
            lo = q
    if best is None:
        print("  warning: can't fit the budget even at lowest quality; use a shorter/smaller clip", file=sys.stderr)
        frames, keys = encode_video(idx_frames, pal, 64.0, keyint, motion)
        best = (64.0, frames, keys)
    return best


# ------------------------------------------------------------------ container
def build_smf(title, pal565, adpcm, a_samples, a_rate, frames, keys, W, H, scale, fps):
    flags = (1 if adpcm else 0) | (2 if frames else 0)
    pos = HDR_SIZE + 512
    a_off = pos if adpcm else 0
    if adpcm: pos += len(adpcm)
    pos = (pos + 3) & ~3
    tab_off = pos if frames else 0
    if frames: pos += (len(frames) + 1) * 4
    offs = []
    for f in frames:
        offs.append(pos); pos += len(f)
    table = b"".join(struct.pack("<I", o | (0x80000000 if k else 0)) for o, k in zip(offs, keys))
    if frames: table += struct.pack("<I", pos)
    dur = max(int(1000 * len(frames) / fps) if frames else 0, int(1000 * a_samples / a_rate) if adpcm else 0)
    hdr = struct.pack(HDR_FMT, b"SMF1", title.encode()[:23].ljust(24, b"\0"), a_off, len(adpcm), a_samples,
                      tab_off, len(frames), dur, a_rate if adpcm else 0, W if frames else 0, H if frames else 0,
                      flags, 0, scale, fps if frames else 0, 0, 0)
    hdr += b"\0" * (HDR_SIZE - len(hdr))
    blob = bytearray(hdr + struct.pack("<256H", *pal565.tolist()) + adpcm)
    blob += b"\0" * (tab_off - len(blob)) if frames else b""
    blob += table + b"".join(frames)
    return bytes(blob)


def parse_smf(blob):
    (magic, title, a_off, a_bytes, a_samples, tab_off, nfr, dur, a_rate, W, H,
     flags, a_codec, scale, fps, vcodec, _) = struct.unpack_from(HDR_FMT, blob, 0)
    assert magic == b"SMF1", "not an SMF1 file"
    return dict(title=title.rstrip(b"\0").decode(errors="replace"), a_off=a_off, a_bytes=a_bytes,
                a_samples=a_samples, tab_off=tab_off, frames=nfr, dur=dur, a_rate=a_rate, W=W, H=H,
                flags=flags, scale=scale, fps=fps)


def decode_video(blob):
    """Reference decoder (mirrors smf.c). Returns (palette565 array, list of HxW index frames)."""
    h = parse_smf(blob)
    pal = np.frombuffer(blob, "<u2", 256, HDR_SIZE)
    W, H = h["W"], h["H"]
    bw, bh = W // 4, H // 4
    nb = bw * bh
    out, prev = [], None
    for n in range(h["frames"]):
        e = struct.unpack_from("<I", blob, h["tab_off"] + 4 * n)[0] & 0x7FFFFFFF
        modes = np.frombuffer(blob, np.uint8, (nb + 3) // 4, e)
        p = e + (nb + 3) // 4
        cur = np.zeros((H, W), np.uint8)
        b = 0
        for by in range(bh):
            for bx in range(bw):
                m = (modes[b >> 2] >> ((b & 3) * 2)) & 3
                y, x = by * 4, bx * 4
                if m == 0:
                    cur[y:y + 4, x:x + 4] = prev[y:y + 4, x:x + 4]
                elif m == 1:
                    cur[y:y + 4, x:x + 4] = blob[p]; p += 1
                elif m == 2:
                    c0, c1 = blob[p], blob[p + 1]
                    mask = blob[p + 2] | (blob[p + 3] << 8); p += 4
                    for k in range(16):
                        cur[y + k // 4, x + k % 4] = c1 if (mask >> k) & 1 else c0
                else:
                    dx, dy = blob[p] & 15, blob[p] >> 4; p += 1
                    dx -= 16 if dx > 7 else 0
                    dy -= 16 if dy > 7 else 0
                    cur[y:y + 4, x:x + 4] = prev[y + dy:y + dy + 4, x + dx:x + dx + 4]
                b += 1
        out.append(cur); prev = cur
    return pal, out


# ------------------------------------------------------------------ ffmpeg input
def ffmpeg(args):
    return subprocess.run(["ffmpeg", "-v", "error", "-nostdin"] + args, stdout=subprocess.PIPE, stderr=subprocess.PIPE)


def ff_audio(path, rate, start, dur, norm):
    a = (["-ss", str(start)] if start else []) + ["-i", path] + (["-t", str(dur)] if dur else [])
    a += ["-vn", "-ac", "1", "-ar", str(rate)] + (["-af", "dynaudnorm=p=0.9"] if norm else []) + ["-f", "s16le", "-"]
    p = ffmpeg(a)
    return np.frombuffer(p.stdout[:len(p.stdout) // 2 * 2], "<i2") if p.returncode == 0 else np.zeros(0, np.int16)


def ff_video(path, W, H, fps, start, dur, crop):
    if crop:
        vf = f"fps={fps},scale={W}:{H}:force_original_aspect_ratio=increase:flags=lanczos,crop={W}:{H}"
    else:
        vf = (f"fps={fps},scale={W}:{H}:force_original_aspect_ratio=decrease:flags=lanczos,"
              f"pad={W}:{H}:(ow-iw)/2:(oh-ih)/2:color=black")
    a = (["-ss", str(start)] if start else []) + ["-i", path] + (["-t", str(dur)] if dur else [])
    a += ["-an", "-vf", vf, "-pix_fmt", "rgb24", "-f", "rawvideo", "-"]
    p = ffmpeg(a)
    if p.returncode != 0:
        return np.zeros((0, H, W, 3), np.uint8)
    n = len(p.stdout) // (W * H * 3)
    return np.frombuffer(p.stdout[:n * W * H * 3], np.uint8).reshape(n, H, W, 3)


# ------------------------------------------------------------------ commands
def cmd_convert(a):
    ext = os.path.splitext(a.input)[1].lower()
    want_v = not (a.audio_only or (ext in AUDIO_EXT and not a.video_only))
    want_a = not a.video_only and not a.no_audio
    W, H = map(int, a.size.lower().split("x"))
    if W % 4 or H % 4: sys.exit("size must be multiples of 4")
    scale = a.scale or max(1, min(160 // W, 128 // H))
    if W * scale > 160 or H * scale > 128: sys.exit("size x scale exceeds the 160x128 screen")
    if a.audio_rate > 22050: sys.exit("audio rate max is 22050")

    adpcm, a_samples = b"", 0
    if want_a:
        pcm = ff_audio(a.input, a.audio_rate, a.start, a.duration, a.normalize)
        if len(pcm):
            a_samples = len(pcm)
            print(f"audio: {a_samples / a.audio_rate:.1f}s @ {a.audio_rate} Hz", file=sys.stderr)
            adpcm = adpcm_encode(pcm)
    frames, keys, pal565 = [], [], np.zeros(256, np.uint16)
    if want_v:
        rgb = ff_video(a.input, W, H, a.fps, a.start, a.duration, a.crop)
        if len(rgb):
            print(f"video: {len(rgb)} frames {W}x{H} (x{scale}) @ {a.fps} fps", file=sys.stderr)
            pal565, pal_f = build_palette(rgb)
            idx = quantize(rgb, pal_f)
            del rgb
            keyint = max(1, round(a.keyint * a.fps))
            if a.fit_kb:
                budget = a.fit_kb * 1024 - HDR_SIZE - 512 - len(adpcm)
                if budget <= 0: sys.exit("audio alone exceeds --fit-kb; lower --audio-rate or shorten the clip")
                q, frames, keys = fit_video(idx, pal_f, budget, keyint, not a.no_motion, a.quality)
            else:
                frames, keys = encode_video(idx, pal_f, a.quality, keyint, not a.no_motion)
        elif not adpcm:
            sys.exit("no video or audio could be read from the input")
    if not adpcm and not frames: sys.exit("nothing to write")
    title = a.title or os.path.splitext(os.path.basename(a.input))[0]
    blob = build_smf(title, pal565, adpcm, a_samples, a.audio_rate, frames, keys, W, H, scale, a.fps)
    open(a.output, "wb").write(blob)
    print(f"wrote {a.output}: {len(blob) / 1024:.1f} KB "
          f"(audio {len(adpcm) / 1024:.1f} KB, video {sum(map(len, frames)) / 1024:.1f} KB) "
          f"= {100 * len(blob) / DRIVE_SIZE:.0f}% of the Sprig drive", file=sys.stderr)


def cmd_info(a):
    blob = open(a.file, "rb").read()
    h = parse_smf(blob)
    print(f"title    : {h['title']}\nsize     : {len(blob) / 1024:.1f} KB\nduration : {h['dur'] / 1000:.1f} s")
    if h["flags"] & 1: print(f"audio    : IMA-ADPCM mono {h['a_rate']} Hz, {h['a_bytes'] / 1024:.1f} KB")
    if h["flags"] & 2: print(f"video    : {h['frames']} frames {h['W']}x{h['H']} x{h['scale']} @ {h['fps']} fps, 256-colour palette")


def cmd_preview(a):
    blob = open(a.file, "rb").read()
    h = parse_smf(blob)
    with tempfile.TemporaryDirectory() as td:
        inputs, extra = [], []
        if h["flags"] & 1:
            pcm = adpcm_decode(blob[h["a_off"]:h["a_off"] + h["a_bytes"]], h["a_samples"])
            wp = os.path.join(td, "a.wav")
            with wave.open(wp, "wb") as w:
                w.setnchannels(1); w.setsampwidth(2); w.setframerate(h["a_rate"]); w.writeframes(pcm.tobytes())
            extra = ["-i", wp]
        if h["flags"] & 2:
            pal, fr = decode_video(blob)
            rgb = rgb565_to_rgb(pal).astype(np.uint8)
            s = h["scale"]
            raw = b"".join(np.repeat(np.repeat(rgb[f], s, 0), s, 1).tobytes() for f in fr)
            cmd = ["ffmpeg", "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgb24",
                   "-s", f"{h['W'] * s}x{h['H'] * s}", "-r", str(h["fps"]), "-i", "-"] + extra
            cmd += ["-c:v", "libx264", "-pix_fmt", "yuv420p", a.output]
            subprocess.run(cmd, input=raw, check=True)
        else:
            subprocess.run(["ffmpeg", "-y", "-v", "error"] + extra + [a.output], check=True)
    print("wrote", a.output, file=sys.stderr)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    c = sp.add_parser("convert"); c.set_defaults(fn=cmd_convert)
    c.add_argument("input"); c.add_argument("-o", "--output", required=True)
    c.add_argument("--title"); c.add_argument("--size", default="80x64", help="stored video size, multiples of 4 (default 80x64, shown x2)")
    c.add_argument("--scale", type=int, help="integer upscale on screen (default: largest that fits 160x128)")
    c.add_argument("--fps", type=int, default=12); c.add_argument("--keyint", type=float, default=2.0, help="seconds between keyframes (seek points)")
    c.add_argument("--audio-rate", type=int, default=11025); c.add_argument("--normalize", action="store_true")
    c.add_argument("--fit-kb", type=int, help="shrink video quality until the whole file is <= this many KB")
    c.add_argument("--quality", type=float, default=1.0, help="video error tolerance multiplier (higher = smaller/blockier)")
    c.add_argument("--start", type=float); c.add_argument("--duration", type=float)
    c.add_argument("--audio-only", action="store_true"); c.add_argument("--video-only", action="store_true")
    c.add_argument("--no-audio", action="store_true"); c.add_argument("--no-motion", action="store_true")
    c.add_argument("--crop", action="store_true", help="fill the frame instead of letterboxing")
    i = sp.add_parser("info"); i.set_defaults(fn=cmd_info); i.add_argument("file")
    v = sp.add_parser("preview"); v.set_defaults(fn=cmd_preview); v.add_argument("file"); v.add_argument("output")
    a = ap.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()
