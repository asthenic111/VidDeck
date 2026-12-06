"""Generate the VidDeck A/V sync (lip sync) test patterns.

One file per common frame rate: 1920x1080 progressive, 60 seconds, H.264 +
AAC 48 kHz stereo. Every nominal second (24, 25, 30, 50 or 60 frames; the
NTSC rates use the same frame counts) one frame flashes white and a 1 kHz
beep of exactly one frame duration starts at that frame's start time. A
marker on a +-half-second ruler and a clock hand reach the centre / 12
o'clock at the flash. Where the marker is when the beep is heard gives the
audio lead (left, negative) or lag (right, positive) in frames and ms.

Usage (Python 3 with Pillow, FFmpeg on PATH), from this folder:
    python generate_av_sync.py [--out ../media] [--seconds 60] [rate ...]
Rates: 23.976 24 25 29.97 30 50 59.94 60 (default: all).
"""

from __future__ import annotations

import argparse
import math
import struct
import subprocess
import tempfile
import wave
from fractions import Fraction
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

W, H = 1920, 1080
SAMPLE_RATE = 48000
BEEP_HZ = 1000
BEEP_PEAK = 10 ** (-18 / 20)  # -18 dBFS, like the other bundled tones
RATES = {
    "23.976": (Fraction(24000, 1001), 24, "23.976"),
    "24": (Fraction(24), 24, "24"),
    "25": (Fraction(25), 25, "25"),
    "29.97": (Fraction(30000, 1001), 30, "29.97"),
    "30": (Fraction(30), 30, "30"),
    "50": (Fraction(50), 50, "50"),
    "59.94": (Fraction(60000, 1001), 60, "59.94"),
    "60": (Fraction(60), 60, "60"),
}
BG = (24, 26, 30)
FG = (235, 238, 242)
DIM = (120, 128, 138)
ACCENT = (43, 209, 190)


def font(size: int, bold: bool = False) -> ImageFont.FreeTypeFont:
    name = "arialbd.ttf" if bold else "arial.ttf"
    return ImageFont.truetype(str(Path("C:/Windows/Fonts") / name), size)


def file_name(label: str, seconds: int) -> str:
    return f"AV_Sync_Check_1080p{label.replace('.', '_')}_{seconds}s.mp4"


def make_background(label: str, cycle: int, frame_ms: float) -> Image.Image:
    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    d.text((W // 2, 70), "A/V SYNC CHECK", fill=FG, font=font(64, True), anchor="mm")
    d.text((W // 2, 135), f"1080p {label} fps  -  flash + 1 kHz beep every {cycle} frames",
           fill=DIM, font=font(34), anchor="mm")
    # Ruler: -half .. +half frames around the flash.
    half = cycle // 2
    x0, x1, y = 160, W - 160, 820
    d.line((x0, y, x1, y), fill=DIM, width=4)
    for k in range(-half, half + 1):
        x = x0 + (x1 - x0) * (k + half) / (2 * half)
        major = k == 0 or k % (5 if cycle <= 30 else 10) == 0
        d.line((x, y - (34 if major else 16), x, y + (34 if major else 16)),
               fill=ACCENT if k == 0 else (FG if major else DIM), width=6 if k == 0 else 3)
        if major:
            d.text((x, y + 62), f"{k:+d}" if k else "0", fill=FG, font=font(30, True), anchor="mm")
            d.text((x, y + 100), f"{k * frame_ms:+.0f} ms" if k else "0 ms", fill=DIM, font=font(24), anchor="mm")
    d.text((x0, y - 70), "beep heard here: audio EARLY", fill=DIM, font=font(26), anchor="lm")
    d.text((x1, y - 70), "beep heard here: audio LATE", fill=DIM, font=font(26), anchor="rm")
    d.text((W // 2, H - 40), "VidDeck test pattern  -  CC0 1.0", fill=DIM, font=font(22), anchor="mm")
    return img


def render_frame(bg: Image.Image, n: int, cycle: int, rate: Fraction, label: str) -> bytes:
    img = bg.copy()
    d = ImageDraw.Draw(img)
    phase = n % cycle
    flash = phase == 0
    # Flash disc.
    cx, cy, r = W // 2 - 420, 470, 190
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(255, 255, 255) if flash else (52, 56, 64))
    if flash:
        d.text((cx, cy), "BEEP", fill=(0, 0, 0), font=font(70, True), anchor="mm")
    # Clock hand: 12 o'clock at the flash.
    hx, hy, hr = W // 2 + 420, 470, 190
    d.ellipse((hx - hr, hy - hr, hx + hr, hy + hr), outline=DIM, width=6)
    d.line((hx, hy - hr, hx, hy - hr + 34), fill=ACCENT, width=8)
    angle = 2 * math.pi * phase / cycle
    d.line((hx, hy, hx + (hr - 18) * math.sin(angle), hy - (hr - 18) * math.cos(angle)), fill=FG, width=10)
    d.ellipse((hx - 12, hy - 12, hx + 12, hy + 12), fill=FG)
    # Ruler marker: offset in frames from the nearest flash.
    half = cycle // 2
    offset = ((phase + half) % cycle) - half
    x0, x1, y = 160, W - 160, 820
    mx = x0 + (x1 - x0) * (offset + half) / (2 * half)
    d.polygon([(mx, y - 40), (mx - 26, y - 90), (mx + 26, y - 90)], fill=(255, 255, 255) if flash else ACCENT)
    # Frame number and timecode (frame count based, nominal rate).
    secs, frames = divmod(n, cycle)
    tc = f"{secs // 3600:02d}:{secs // 60 % 60:02d}:{secs % 60:02d}:{frames:02d}"
    t = float(n / rate)
    d.text((W // 2, 700), f"frame {n:05d}   TC {tc}   t = {t:.3f} s", fill=FG, font=font(36, True), anchor="mm")
    return img.tobytes()


def write_audio(path: Path, rate: Fraction, cycle: int, frames: int) -> None:
    total = round(frames / rate * SAMPLE_RATE)
    pcm = bytearray(total * 2 * 3)
    beep_len = round(SAMPLE_RATE / rate)  # one frame
    for k in range(0, frames, cycle):
        start = round(k / rate * SAMPLE_RATE)
        for i in range(beep_len):
            s = start + i
            if s >= total:
                break
            v = int(round(BEEP_PEAK * math.sin(2 * math.pi * BEEP_HZ * i / SAMPLE_RATE) * 8388607))
            b = struct.pack("<i", v)[:3]
            pcm[s * 6:s * 6 + 3] = b
            pcm[s * 6 + 3:s * 6 + 6] = b
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(3)
        w.setframerate(SAMPLE_RATE)
        w.writeframes(bytes(pcm))


def generate(key: str, out: Path, seconds: int) -> Path:
    rate, cycle, label = RATES[key]
    frames = cycle * seconds  # whole flash cycles
    frame_ms = 1000 / float(rate)
    target = out / file_name(label, seconds)
    bg = make_background(label, cycle, frame_ms)
    with tempfile.TemporaryDirectory() as tmp:
        wav = Path(tmp) / "audio.wav"
        write_audio(wav, rate, cycle, frames)
        cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
               "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}",
               "-framerate", f"{rate.numerator}/{rate.denominator}", "-i", "-",
               "-i", str(wav), "-map", "0:v:0", "-map", "1:a:0",
               "-c:v", "libx264", "-preset", "medium", "-crf", "18", "-pix_fmt", "yuv420p",
               "-g", str(cycle), "-color_range", "tv", "-colorspace", "bt709",
               "-color_primaries", "bt709", "-color_trc", "bt709",
               "-c:a", "aac", "-b:a", "320k", "-movflags", "+faststart", str(target)]
        proc = subprocess.Popen(cmd, stdin=subprocess.PIPE)
        assert proc.stdin
        for n in range(frames):
            proc.stdin.write(render_frame(bg, n, cycle, rate, label))
        proc.stdin.close()
        if proc.wait() != 0:
            raise RuntimeError(f"ffmpeg failed for {key}")
    return target


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=Path(__file__).resolve().parents[1] / "media")
    parser.add_argument("--seconds", type=int, default=60)
    parser.add_argument("rates", nargs="*", default=list(RATES))
    args = parser.parse_args()
    for key in args.rates:
        print(generate(key, args.out, args.seconds))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
