"""Synthesize warm, ear-friendly boot melody (sfx_ai_boot.ogg) synced to Option C boot animation.

Beat-synced timeline (2.20s total, 24 kHz mono, 40 kbps / 60 ms Opus):
  0.25s - Bounce 1 land: warm F4 plop-chime
  0.62s - Bounce 2 land: gentle A4 rise
  0.78s - Twin-eye split: playful C5 lift
  1.34s - Quick blink: subtle D5 grace note
  1.48s - Smile + halo bloom: softly rolled Fmaj9 resolve (F4 + A4 + C5 + G5)
"""

import math
import struct
import subprocess
import wave
from pathlib import Path

SR = 24000
OUT_DIR = Path(__file__).parent / "sfx_v3"
OUT_DIR.mkdir(parents=True, exist_ok=True)


def biquad_highpass(buf, fc=180.0, q=0.65):
    w0 = 2.0 * math.pi * fc / SR
    c, s = math.cos(w0), math.sin(w0)
    alpha = s / (2.0 * q)
    b0, b1, b2 = (1.0 + c) / 2.0, -(1.0 + c), (1.0 + c) / 2.0
    a0, a1, a2 = 1.0 + alpha, -2.0 * c, 1.0 - alpha
    b0, b1, b2, a1, a2 = b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0
    x1 = x2 = y1 = y2 = 0.0
    out = [0.0] * len(buf)
    for i, x0 in enumerate(buf):
        y0 = b0 * x0 + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2
        x2, x1 = x1, x0
        y2, y1 = y1, y0
        out[i] = y0
    return out


def biquad_lowpass(buf, fc=2850.0, q=0.60):
    w0 = 2.0 * math.pi * fc / SR
    c, s = math.cos(w0), math.sin(w0)
    alpha = s / (2.0 * q)
    b0, b1, b2 = (1.0 - c) / 2.0, 1.0 - c, (1.0 - c) / 2.0
    a0, a1, a2 = 1.0 + alpha, -2.0 * c, 1.0 - alpha
    b0, b1, b2, a1, a2 = b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0
    x1 = x2 = y1 = y2 = 0.0
    out = [0.0] * len(buf)
    for i, x0 in enumerate(buf):
        y0 = b0 * x0 + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2
        x2, x1 = x1, x0
        y2, y1 = y1, y0
        out[i] = y0
    return out


def schroeder_reverb(buf, wet=0.16):
    n = len(buf)
    combs = [
        (int(0.0233 * SR), 0.50, 0.55),
        (int(0.0297 * SR), 0.48, 0.58),
        (int(0.0361 * SR), 0.46, 0.62),
        (int(0.0419 * SR), 0.44, 0.65),
    ]
    rev = [0.0] * n
    for d, fb, damp in combs:
        cb = [0.0] * d
        idx = 0
        lp = 0.0
        for i, x in enumerate(buf):
            y = cb[idx]
            lp = y * (1.0 - damp) + lp * damp
            cb[idx] = x + lp * fb
            idx = (idx + 1) % d
            rev[i] += y * 0.25
    for d, g in ((int(0.0049 * SR), 0.45), (int(0.0019 * SR), 0.42)):
        ab = [0.0] * d
        idx = 0
        out = [0.0] * n
        for i, x in enumerate(rev):
            b = ab[idx]
            y = -g * x + b
            ab[idx] = x + g * y
            idx = (idx + 1) % d
            out[i] = y
        rev = out
    rev = biquad_lowpass(biquad_highpass(rev, 220.0), 2550.0, q=0.6)
    return [buf[i] * (1.0 - wet * 0.25) + rev[i] * wet for i in range(n)]


def add_warm_tone(buf, start_s, dur_s, freq_hz, amp=1.0, attack_s=0.012, decay_rate=6.5, h2=0.06, bend_cents=8.0):
    n = len(buf)
    i0 = int(start_s * SR)
    m = max(1, int(dur_s * SR))
    phase = 0.0
    for j in range(m):
        idx = i0 + j
        if idx >= n:
            break
        t_s = j / SR
        t_rel = j / max(1, m - 1)
        f_inst = freq_hz * (2.0 ** ((bend_cents * math.exp(-t_s / 0.022)) / 1200.0))
        phase += 2.0 * math.pi * f_inst / SR
        if t_s < attack_s:
            env = 0.5 - 0.5 * math.cos(math.pi * t_s / max(1e-5, attack_s))
        else:
            env = math.exp(-decay_rate * (t_s - attack_s))
        if t_rel > 0.78:
            u = (t_rel - 0.78) / 0.22
            env *= 0.5 + 0.5 * math.cos(math.pi * u)
        core = math.sin(phase)
        warm = h2 * math.exp(-decay_rate * 1.5 * t_s) * math.sin(2.0 * phase)
        buf[idx] += (core + warm) * amp * env


def main():
    dur_s = 2.20
    buf = [0.0] * int(dur_s * SR)

    # Beat-matched to Option C boot animation:
    add_warm_tone(buf, 0.25, 0.28, 349.23, amp=0.62, attack_s=0.010, decay_rate=8.5, h2=0.07, bend_cents=18.0)  # F4 bounce 1
    add_warm_tone(buf, 0.62, 0.24, 440.00, amp=0.58, attack_s=0.010, decay_rate=9.0, h2=0.06, bend_cents=12.0)  # A4 bounce 2
    add_warm_tone(buf, 0.78, 0.36, 523.25, amp=0.66, attack_s=0.014, decay_rate=6.2, h2=0.05, bend_cents=6.0)   # C5 split
    add_warm_tone(buf, 1.34, 0.18, 587.33, amp=0.38, attack_s=0.010, decay_rate=10.5, h2=0.04, bend_cents=4.0)  # D5 blink grace

    # Soft rolled Fmaj9 bloom aligned with smile + halo ring (1.48s)
    add_warm_tone(buf, 1.48, 0.68, 349.23, amp=0.42, attack_s=0.016, decay_rate=3.8, h2=0.04, bend_cents=0.0)   # F4
    add_warm_tone(buf, 1.50, 0.66, 440.00, amp=0.40, attack_s=0.016, decay_rate=4.0, h2=0.04, bend_cents=0.0)   # A4
    add_warm_tone(buf, 1.52, 0.64, 523.25, amp=0.42, attack_s=0.016, decay_rate=4.2, h2=0.04, bend_cents=0.0)   # C5
    add_warm_tone(buf, 1.54, 0.62, 659.25, amp=0.32, attack_s=0.018, decay_rate=4.5, h2=0.03, bend_cents=0.0)   # E5
    add_warm_tone(buf, 1.56, 0.60, 783.99, amp=0.28, attack_s=0.020, decay_rate=4.8, h2=0.02, bend_cents=0.0)   # G5

    buf = biquad_highpass(buf, 180.0, q=0.65)
    buf = biquad_lowpass(buf, 2850.0, q=0.60)
    buf = biquad_lowpass(buf, 3200.0, q=0.60)
    buf = schroeder_reverb(buf, wet=0.16)

    fo = min(len(buf), int(0.05 * SR))
    for i in range(fo):
        buf[len(buf) - 1 - i] *= i / max(1, fo)

    target = 10.0 ** (-9.8 / 20.0)
    peak = max((abs(x) for x in buf), default=1.0)
    scale = (target / peak) if peak > 1e-6 else 1.0
    samples = [max(-0.99, min(0.99, x * scale)) for x in buf]

    wav_path = OUT_DIR / "sfx_ai_boot.wav"
    ogg_path = OUT_DIR / "sfx_ai_boot.ogg"
    pcm = b"".join(struct.pack("<h", int(max(-1.0, min(1.0, s)) * 32767.0)) for s in samples)
    with wave.open(str(wav_path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(SR)
        wf.writeframes(pcm)

    subprocess.run(
        [
            "ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
            "-i", str(wav_path),
            "-c:a", "libopus", "-b:a", "40k", "-frame_duration", "60",
            "-application", "audio", "-ar", str(SR), "-ac", "1",
            str(ogg_path),
        ],
        check=True,
    )
    print(f"OK: {ogg_path} ({ogg_path.stat().st_size} bytes, peak=-9.8 dBFS, dur={dur_s:.2f}s)")


if __name__ == "__main__":
    main()
