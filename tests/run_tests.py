#!/usr/bin/env python3
"""Round-trip test: synthetic clip -> smf.py encoder -> C decoder (smf.c) must equal the Python decoder.
Needs gcc, numpy, ffmpeg.   python3 tests/run_tests.py"""
import os, subprocess, sys, tempfile
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import smf

def synth(n=40, W=80, H=64):
    ys, xs = np.mgrid[0:H, 0:W]
    out = []
    for t in range(n):
        img = np.zeros((H, W, 3), np.uint8)
        img[..., 0] = (xs * 3 + t * 4) % 256          # scrolling gradient (exercises MOVE)
        img[..., 1] = (ys * 4) % 256
        img[..., 2] = 120
        cx, cy = 10 + t * 1.5, 30 + 15 * np.sin(t / 5)
        img[((xs - cx) ** 2 + (ys - cy) ** 2) < 64] = (255, 255, 0)   # moving disc
        out.append(img)
    return np.array(out)

def main():
    rgb = synth()
    pal565, pal_f = smf.build_palette(rgb)
    idx = smf.quantize(rgb, pal_f)
    t = np.arange(11025 * 2) / 11025
    pcm = (12000 * np.sin(2 * np.pi * 440 * t) * np.sin(2 * np.pi * 2 * t)).astype(np.int16)
    adpcm = smf.adpcm_encode(pcm)
    frames, keys = smf.encode_video(idx, pal_f, 1.0, 10)
    blob = smf.build_smf("test", pal565, adpcm, len(pcm), 11025, frames, keys, 80, 64, 2, 12)
    # sizes
    raw = rgb.size
    print(f"raw video {raw/1024:.0f} KB -> {sum(map(len, frames))/1024:.1f} KB ({raw/sum(map(len,frames)):.0f}x), audio {len(adpcm)/1024:.1f} KB")
    with tempfile.TemporaryDirectory() as td:
        p = os.path.join(td, "t.smf"); open(p, "wb").write(blob)
        exe = os.path.join(td, "host_test")
        subprocess.run(["gcc", "-O2", "-Wall", f"-I{HERE}/../src", f"{HERE}/host_test.c", f"{HERE}/../src/smf.c", "-o", exe], check=True)
        r = subprocess.run([exe, p, os.path.join(td, "f.bin"), os.path.join(td, "a.raw")], capture_output=True, text=True)
        print(r.stdout.strip())
        assert r.returncode == 0, r.stdout + r.stderr
        c_frames = np.fromfile(os.path.join(td, "f.bin"), np.uint8).reshape(-1, 64, 80)
        _, py_frames = smf.decode_video(blob)
        assert len(c_frames) == len(py_frames) == len(idx)
        for i, (a, b) in enumerate(zip(c_frames, py_frames)):
            assert (a == b).all(), f"frame {i}: C and Python decoders differ"
        c_pcm = np.fromfile(os.path.join(td, "a.raw"), np.int16)
        assert (c_pcm == smf.adpcm_decode(blob[128+512:128+512+len(adpcm)], len(pcm))).all(), "ADPCM mismatch"
        err = np.mean((rgb.astype(float) - smf.rgb565_to_rgb(pal565)[c_frames]) ** 2)
        snr = 10 * np.log10(np.mean(pcm.astype(float) ** 2) / np.mean((pcm.astype(float) - c_pcm) ** 2))
        print(f"C == Python decoders; video MSE {err:.1f}; audio SNR {snr:.1f} dB")
    print("ALL OK")

main()
