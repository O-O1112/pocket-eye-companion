import base64
import math
import struct
import subprocess
import wave
from pathlib import Path

SR = 24000
OUT_DIR = Path(__file__).parent / "out_preview_v3"
OGG_V3_DIR = Path(__file__).parent / "out_v3"
OGG_V2_DIR = Path(__file__).parent / "out_v2"
OUT_DIR.mkdir(parents=True, exist_ok=True)
OGG_V3_DIR.mkdir(parents=True, exist_ok=True)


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


def biquad_lowpass(buf, fc=2900.0, q=0.60):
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


def schroeder_reverb(buf, wet=0.14):
    if wet <= 0.0:
        return buf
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
            idx += 1
            if idx == d:
                idx = 0
            rev[i] += y * 0.25
    for d, g in ((int(0.0049 * SR), 0.45), (int(0.0019 * SR), 0.42)):
        ab = [0.0] * d
        idx = 0
        out = [0.0] * n
        for i, x in enumerate(rev):
            b = ab[idx]
            y = -g * x + b
            ab[idx] = x + g * y
            idx += 1
            if idx == d:
                idx = 0
            out[i] = y
        rev = out
    rev = biquad_lowpass(biquad_highpass(rev, 220.0), 2600.0, q=0.6)
    return [buf[i] * (1.0 - wet * 0.25) + rev[i] * wet for i in range(n)]


def add_warm_tone(
    buf,
    start_s,
    dur_s,
    freq_hz,
    amp=1.0,
    attack_s=0.012,
    decay_rate=9.0,
    h2=0.06,
    fm_index=0.08,
    fm_decay=36.0,
    bend_cents=6.0,
    bend_tau_s=0.018,
):
    """Velvety, rounded tone designed specifically for tiny 1W speakers (zero shrill harmonics)."""
    n = len(buf)
    i0 = int(start_s * SR)
    m = max(1, int(dur_s * SR))
    phase = 0.0
    phase_mod = 0.0
    for j in range(m):
        idx = i0 + j
        if idx >= n:
            break
        t_s = j / SR
        t_rel = j / max(1, m - 1)
        cents = bend_cents * math.exp(-t_s / max(0.002, bend_tau_s))
        f_inst = freq_hz * (2.0 ** (cents / 1200.0))
        phase += 2.0 * math.pi * f_inst / SR
        phase_mod += 2.0 * math.pi * (f_inst * 2.0) / SR

        if t_s < attack_s:
            env = 0.5 - 0.5 * math.cos(math.pi * t_s / max(1e-5, attack_s))
        else:
            env = math.exp(-decay_rate * (t_s - attack_s))
        if t_rel > 0.80:
            u = (t_rel - 0.80) / 0.20
            env *= 0.5 + 0.5 * math.cos(math.pi * u)

        mod = fm_index * math.exp(-fm_decay * t_s) * math.sin(phase_mod)
        core = math.sin(phase + mod)
        warm = h2 * math.exp(-decay_rate * 1.6 * t_s) * math.sin(2.0 * phase)
        buf[idx] += (core + warm) * amp * env


def finalize_pcm(buf, target_peak_db=-10.5, hp_hz=180.0, lp_hz=3000.0, wet=0.14):
    buf = biquad_highpass(buf, hp_hz, q=0.65)
    # 2-stage gentle low-pass rolls off harsh 3-6 kHz micro-speaker screech smoothly
    buf = biquad_lowpass(buf, lp_hz, q=0.60)
    buf = biquad_lowpass(buf, lp_hz * 1.15, q=0.60)
    buf = schroeder_reverb(buf, wet=wet)

    fi = min(len(buf), int(0.006 * SR))
    fo = min(len(buf), int(0.024 * SR))
    for i in range(fi):
        buf[i] *= i / max(1, fi)
    for i in range(fo):
        buf[len(buf) - 1 - i] *= i / max(1, fo)

    target = 10.0 ** (target_peak_db / 20.0)
    peak = max((abs(x) for x in buf), default=1.0)
    scale = (target / peak) if peak > 1e-6 else 1.0
    return [max(-0.99, min(0.99, x * scale)) for x in buf]


def write_wav(path, samples):
    pcm = b"".join(struct.pack("<h", int(max(-1.0, min(1.0, s)) * 32767.0)) for s in samples)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(SR)
        wf.writeframes(pcm)


def encode_mp3(wav_path, mp3_path):
    subprocess.run(
        ["ffmpeg", "-y", "-hide_banner", "-loglevel", "error", "-i", str(wav_path),
         "-c:a", "libmp3lame", "-b:a", "128k", "-ar", str(SR), "-ac", "1", str(mp3_path)],
        check=True,
    )


def encode_opus_ogg(wav_path, ogg_path):
    subprocess.run(
        ["ffmpeg", "-y", "-hide_banner", "-loglevel", "error", "-i", str(wav_path),
         "-c:a", "libopus", "-b:a", "40k", "-ac", "1", "-ar", "24000",
         "-application", "audio", "-frame_duration", "60", str(ogg_path)],
        check=True,
    )


def read_ogg_as_24k_floats(ogg_path):
    tmp = OGG_V3_DIR / "_tmp.wav"
    subprocess.run(
        ["ffmpeg", "-y", "-hide_banner", "-loglevel", "error", "-i", str(ogg_path),
         "-ar", str(SR), "-ac", "1", "-f", "wav", str(tmp)],
        check=True,
    )
    with wave.open(str(tmp), "rb") as wf:
        raw = wf.readframes(wf.getnframes())
    tmp.unlink(missing_ok=True)
    return [s[0] / 32768.0 for s in struct.iter_unpack("<h", raw)]


def build_air_v3():
    """Warm, soft, velvety C4-G5 palette (-10.5 to -12.5 dBFS, zero harsh >3kHz spikes)."""
    sounds = {}
    labels = {}

    # 1. sfx_ai_click — Reply Start / UI tap (0.11s, whisper-soft wood/felt tap at G4)
    buf = [0.0] * int(0.11 * SR)
    add_warm_tone(buf, 0.000, 0.095, 392.00, amp=1.0, attack_s=0.008, decay_rate=22.0,
                  h2=0.06, fm_index=0.07, fm_decay=55.0, bend_cents=12.0, bend_tau_s=0.012)
    sounds["sfx_ai_click"] = finalize_pcm(buf, target_peak_db=-12.5, hp_hz=180.0, lp_hz=2600.0, wet=0.04)
    labels["sfx_ai_click"] = "AI 開始回覆 / 輕觸按鍵 (0.11s 極柔 G4，-12.5 dBFS)"

    # 2. sfx_ai_toggle_on — Listen Start (0.30s, gentle warm G4 -> C5)
    buf = [0.0] * int(0.30 * SR)
    add_warm_tone(buf, 0.000, 0.19, 392.00, amp=0.78, attack_s=0.011, decay_rate=11.0,
                  h2=0.06, fm_index=0.08, bend_cents=6.0)
    add_warm_tone(buf, 0.068, 0.22, 523.25, amp=0.95, attack_s=0.011, decay_rate=9.8,
                  h2=0.05, fm_index=0.08, bend_cents=5.0)
    sounds["sfx_ai_toggle_on"] = finalize_pcm(buf, target_peak_db=-10.8, hp_hz=180.0, lp_hz=2800.0, wet=0.14)
    labels["sfx_ai_toggle_on"] = "開始輸入語音 (0.30s 溫潤 G4→C5，-10.8 dBFS)"

    # 3. sfx_ai_toggle_off — Listen Stop (0.28s, soft mellow C5 -> G4)
    buf = [0.0] * int(0.28 * SR)
    add_warm_tone(buf, 0.000, 0.17, 523.25, amp=0.80, attack_s=0.012, decay_rate=12.0,
                  h2=0.05, fm_index=0.05, bend_cents=-5.0)
    add_warm_tone(buf, 0.068, 0.20, 392.00, amp=0.90, attack_s=0.013, decay_rate=10.5,
                  h2=0.04, fm_index=0.04, bend_cents=-6.0)
    sounds["sfx_ai_toggle_off"] = finalize_pcm(buf, target_peak_db=-11.2, hp_hz=180.0, lp_hz=2500.0, wet=0.14)
    labels["sfx_ai_toggle_off"] = "結束輸入語音 (0.28s 柔和收束 C5→G4，-11.2 dBFS)"

    # 4. sfx_ai_card — Card / Weather / Translation (0.36s, warm C4-G4-C5 cushion)
    buf = [0.0] * int(0.36 * SR)
    for t, f, a in ((0.000, 392.00, 0.65), (0.048, 493.88, 0.78), (0.098, 587.33, 0.90)):
        add_warm_tone(buf, t, 0.25, f, amp=a, attack_s=0.012, decay_rate=10.0,
                      h2=0.06, fm_index=0.06, bend_cents=4.0)
    sounds["sfx_ai_card"] = finalize_pcm(buf, target_peak_db=-11.0, hp_hz=180.0, lp_hz=2900.0, wet=0.16)
    labels["sfx_ai_card"] = "卡片展開 / 天氣 / 翻譯 (0.36s 柔暖 G4-B4-D5)"

    # 5. sfx_ai_style — Theme / Pack Switch (0.42s, soft Fmaj7 warmth)
    buf = [0.0] * int(0.42 * SR)
    for t, f, a in ((0.000, 349.23, 0.65), (0.046, 440.00, 0.76), (0.096, 523.25, 0.86), (0.150, 659.25, 0.70)):
        add_warm_tone(buf, t, 0.26, f, amp=a, attack_s=0.012, decay_rate=8.8,
                      h2=0.06, fm_index=0.06, bend_cents=3.0)
    sounds["sfx_ai_style"] = finalize_pcm(buf, target_peak_db=-10.8, hp_hz=180.0, lp_hz=2900.0, wet=0.18)
    labels["sfx_ai_style"] = "切換造型 / 音效包 (0.42s 柔和 Fmaj7)"

    # 6. sfx_ai_wake — Wake Screen (0.34s, mellow lift C4 -> G4 -> A4)
    buf = [0.0] * int(0.34 * SR)
    add_warm_tone(buf, 0.000, 0.22, 349.23, amp=0.72, attack_s=0.015, decay_rate=9.5, h2=0.06, fm_index=0.05)
    add_warm_tone(buf, 0.070, 0.25, 523.25, amp=0.92, attack_s=0.014, decay_rate=8.8, h2=0.05, fm_index=0.06)
    sounds["sfx_ai_wake"] = finalize_pcm(buf, target_peak_db=-11.2, hp_hz=180.0, lp_hz=2700.0, wet=0.17)
    labels["sfx_ai_wake"] = "喚醒螢幕 (0.34s 緩升 F4→C5)"

    # 7. sfx_ai_sleep — Soft Sleep (0.36s, cozy exhale D5 -> G4)
    buf = [0.0] * int(0.36 * SR)
    add_warm_tone(buf, 0.000, 0.22, 440.00, amp=0.78, attack_s=0.015, decay_rate=9.8, h2=0.04, fm_index=0.03, bend_cents=-5.0)
    add_warm_tone(buf, 0.088, 0.26, 293.66, amp=0.85, attack_s=0.016, decay_rate=8.8, h2=0.04, fm_index=0.02, bend_cents=-7.0)
    sounds["sfx_ai_sleep"] = finalize_pcm(buf, target_peak_db=-12.0, hp_hz=160.0, lp_hz=2200.0, wet=0.18)
    labels["sfx_ai_sleep"] = "進入休眠 (0.36s 低柔 A4→D4)"

    # 8. sfx_ai_timer_start — Timer Start (0.44s)
    buf = [0.0] * int(0.44 * SR)
    for t, f, a in ((0.000, 329.63, 0.72), (0.080, 440.00, 0.85), (0.160, 587.33, 0.96)):
        add_warm_tone(buf, t, 0.27, f, amp=a, attack_s=0.010, decay_rate=9.2, h2=0.06, fm_index=0.07)
    sounds["sfx_ai_timer_start"] = finalize_pcm(buf, target_peak_db=-10.2, hp_hz=180.0, lp_hz=2900.0, wet=0.16)
    labels["sfx_ai_timer_start"] = "計時 / 番茄鐘開始 (0.44s 穩重三音)"

    # 9. sfx_ai_timer_done — Timer Complete (0.76s, gentle clear chime, never jarring)
    buf = [0.0] * int(0.76 * SR)
    for t, f, a in ((0.000, 392.00, 0.75), (0.090, 493.88, 0.82), (0.180, 587.33, 0.90), (0.285, 783.99, 0.92)):
        add_warm_tone(buf, t, 0.46, f, amp=a, attack_s=0.012, decay_rate=6.2, h2=0.06, fm_index=0.08)
    sounds["sfx_ai_timer_done"] = finalize_pcm(buf, target_peak_db=-8.8, hp_hz=180.0, lp_hz=3100.0, wet=0.20)
    labels["sfx_ai_timer_done"] = "計時 / 番茄鐘完成 (0.76s 溫潤和弦，-8.8 dBFS)"

    # 10. sfx_ai_demo — Emotion Demo (0.46s)
    buf = [0.0] * int(0.46 * SR)
    for t, f, a in ((0.000, 392.00, 0.72), (0.070, 493.88, 0.82), (0.140, 587.33, 0.88), (0.220, 783.99, 0.94)):
        add_warm_tone(buf, t, 0.23, f, amp=a, attack_s=0.010, decay_rate=10.5, h2=0.06, fm_index=0.07, bend_cents=8.0)
    sounds["sfx_ai_demo"] = finalize_pcm(buf, target_peak_db=-10.2, hp_hz=180.0, lp_hz=3000.0, wet=0.15)
    labels["sfx_ai_demo"] = "表情展示 (0.46s 圓潤輕跳)"

    return sounds, labels


def silence(sec):
    return [0.0] * int(sec * SR)


def main():
    sounds, labels = build_air_v3()
    total_ogg = 0
    for name, samples in sounds.items():
        wav_path = OUT_DIR / f"{name}_v3.wav"
        mp3_path = OUT_DIR / f"{name}_v3.mp3"
        ogg_path = OGG_V3_DIR / f"{name}.ogg"
        write_wav(wav_path, samples)
        encode_mp3(wav_path, mp3_path)
        encode_opus_ogg(wav_path, ogg_path)
        ogg_bytes = ogg_path.read_bytes()
        pos = ogg_bytes.find(b"OpusHead")
        assert pos != -1 and struct.unpack_from("<I", ogg_bytes, pos + 12)[0] == 24000
        total_ogg += len(ogg_bytes)
        pk = 20.0 * math.log10(max(1e-9, max(abs(x) for x in samples)))
        print(f"OK {name}.ogg: {len(ogg_bytes):5d} B | {len(samples)/SR:.2f}s | 24000Hz | peak {pk:.1f} dBFS")
    print(f"TOTAL_AIR_V3_OGG: {total_ogg} bytes ({total_ogg/1024:.1f} KB)")

    # Preview reels
    flow = silence(0.15) + sounds["sfx_ai_toggle_on"] + silence(0.9) + sounds["sfx_ai_toggle_off"] + silence(0.7) + sounds["sfx_ai_click"] + silence(0.4)
    write_wav(OUT_DIR / "preview_01_對話流程模擬_v3.wav", flow)
    encode_mp3(OUT_DIR / "preview_01_對話流程模擬_v3.wav", OUT_DIR / "preview_01_對話流程模擬_v3.mp3")

    ab = silence(0.15)
    for cue in ("sfx_ai_toggle_on", "sfx_ai_toggle_off", "sfx_ai_click"):
        v2p = OGG_V2_DIR / f"{cue}.ogg"
        if v2p.exists():
            ab += read_ogg_as_24k_floats(v2p) + silence(0.55) + sounds[cue] + silence(1.0)
    write_wav(OUT_DIR / "preview_02_v2刺耳_vs_v3柔音.wav", ab)
    encode_mp3(OUT_DIR / "preview_02_v2刺耳_vs_v3柔音.wav", OUT_DIR / "preview_02_v2刺耳_vs_v3柔音.mp3")

    # Inline base64 HTML audition board
    items = [
        ("preview_01_對話流程模擬_v3.mp3", "v3 溫潤對話流程（開始 → 結束 → 回覆）", True),
        ("preview_02_v2刺耳_vs_v3柔音.mp3", "v2 (高尖大聲) vs v3 (柔暖降音) A/B 對比", True),
    ] + [(f"{n}_v3.mp3", f"{n} — {labels[n]}", False) for n in (
        "sfx_ai_toggle_on", "sfx_ai_toggle_off", "sfx_ai_click", "sfx_ai_card",
        "sfx_ai_style", "sfx_ai_wake", "sfx_ai_sleep", "sfx_ai_timer_start",
        "sfx_ai_timer_done", "sfx_ai_demo",
    )]
    cards = []
    for fn, title, feat in items:
        b64 = base64.b64encode((OUT_DIR / fn).read_bytes()).decode("ascii")
        cls = "card featured" if feat else "card"
        cards.append(
            f'<div class="{cls}"><div class="row"><div class="label">{title}</div>'
            f'<button type="button" onclick="playBtn(this)">播放</button></div>'
            f'<audio controls preload="auto" src="data:audio/mpeg;base64,{b64}"></audio></div>'
        )
    html = f"""<!doctype html><html lang="zh-Hant"><head><meta charset="utf-8">
<title>AI Passport 音效試聽台 (Air v3 柔音版)</title>
<style>
  body {{ font-family: "Microsoft JhengHei", system-ui, sans-serif; background: #12141a; color: #eceff6; max-width: 780px; margin: 28px auto; padding: 0 20px; }}
  h1 {{ font-size: 21px; margin-bottom: 6px; }}
  p.sub {{ color: #8c95ab; font-size: 13px; margin: 0 0 18px; }}
  .card {{ background: #191c24; border: 1px solid #262b38; border-radius: 12px; padding: 12px 16px; margin-bottom: 10px; display: flex; flex-direction: column; gap: 8px; }}
  .card.featured {{ background: #202433; border-color: #8c9eff; }}
  .row {{ display: flex; justify-content: space-between; align-items: center; gap: 12px; }}
  .label {{ font-size: 14px; color: #e4e8f2; }}
  button {{ background: #6b7cff; color: #fff; border: 0; border-radius: 8px; padding: 5px 14px; font-size: 13px; cursor: pointer; }}
  audio {{ width: 100%; height: 34px; }}
</style></head><body>
<h1>AI Passport 24 kHz 音效試聽台（Air v3 · 溫潤柔音版）</h1>
<p class="sub">音量下修 7–9 dB（-10.2 ~ -12.5 dBFS）· 音高下移 4–5 度（C4–G5）· 雙階柔低通 ≤3 kHz · 零刺耳泛音與噪音</p>
{"".join(cards)}
<script>function playBtn(b){{const a=b.closest('.card').querySelector('audio');document.querySelectorAll('audio').forEach(x=>{{if(x!==a){{x.pause();x.currentTime=0;}}}});a.currentTime=0;a.play();}}</script>
</body></html>"""
    (OUT_DIR / "試聽面板_v3.html").write_text(html, encoding="utf-8")
    print(f"WROTE {OUT_DIR / '試聽面板_v3.html'}")


if __name__ == "__main__":
    main()
