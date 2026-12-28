#!/usr/bin/env python3
"""Generates deterministic, mastered, click-free 48 kHz 16-bit PCM WAV cues in assets/audio/."""

from __future__ import annotations

import math
import struct
import wave
from pathlib import Path

SAMPLE_RATE = 48000
PEAK_CEILING = 0.891  # -1.0 dBFS ceiling to guarantee zero clipping.


def apply_fade(samples: list[float], attack_ms: float = 1.5, release_ms: float = 6.0) -> list[float]:
    n = len(samples)
    attack_n = min(n, max(1, int(SAMPLE_RATE * attack_ms / 1000.0)))
    release_n = min(n, max(1, int(SAMPLE_RATE * release_ms / 1000.0)))
    out = list(samples)
    for i in range(attack_n):
        out[i] *= 0.5 * (1.0 - math.cos(math.pi * i / attack_n))
    for i in range(release_n):
        idx = n - 1 - i
        out[idx] *= 0.5 * (1.0 - math.cos(math.pi * i / release_n))
    if out:
        out[0] = 0.0
        out[-1] = 0.0
    return out


def normalize_peak(samples: list[float], target_peak: float = 0.78) -> list[float]:
    peak = max((abs(s) for s in samples), default=0.0)
    if peak <= 1e-9:
        return samples
    scale = min(target_peak, PEAK_CEILING) / peak
    return [max(-PEAK_CEILING, min(PEAK_CEILING, s * scale)) for s in samples]


def write_wav(path: Path, samples: list[float]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    pcm = bytearray()
    for s in samples:
        clamped = max(-1.0, min(1.0, s))
        pcm.extend(struct.pack("<h", int(round(clamped * 32767.0))))
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(SAMPLE_RATE)
        wf.writeframes(bytes(pcm))


def synth_hit() -> list[float]:
    duration_s = 0.042
    n = int(SAMPLE_RATE * duration_s)
    samples = []
    for i in range(n):
        t = i / SAMPLE_RATE
        # Crisp bright esports hit tick: pitched transient + subtle woody harmonic.
        env = math.exp(-t * 95.0)
        transient = math.exp(-t * 420.0)
        freq = 1520.0 + 480.0 * transient
        s = (
            0.70 * math.sin(2.0 * math.pi * freq * t)
            + 0.25 * math.sin(2.0 * math.pi * (freq * 1.98) * t)
            + 0.15 * transient * math.sin(2.0 * math.pi * 3600.0 * t)
        ) * env
        samples.append(s)
    return normalize_peak(apply_fade(samples, attack_ms=0.8, release_ms=8.0), 0.75)


def synth_kill() -> list[float]:
    duration_s = 0.115
    n = int(SAMPLE_RATE * duration_s)
    samples = []
    for i in range(n):
        t = i / SAMPLE_RATE
        # Satisfying two-harmonic ascending confirm chime (A5 + E6).
        env1 = math.exp(-t * 28.0)
        t2 = max(0.0, t - 0.022)
        env2 = math.exp(-t2 * 30.0) if t >= 0.022 else 0.0
        tone1 = (
            0.75 * math.sin(2.0 * math.pi * 880.0 * t)
            + 0.25 * math.sin(2.0 * math.pi * 1760.0 * t)
        ) * env1
        tone2 = (
            0.70 * math.sin(2.0 * math.pi * 1318.51 * t2)
            + 0.25 * math.sin(2.0 * math.pi * 2637.02 * t2)
        ) * env2
        samples.append(tone1 + 0.85 * tone2)
    return normalize_peak(apply_fade(samples, attack_ms=1.2, release_ms=15.0), 0.82)


def synth_miss() -> list[float]:
    duration_s = 0.055
    n = int(SAMPLE_RATE * duration_s)
    samples = []
    for i in range(n):
        t = i / SAMPLE_RATE
        env = math.exp(-t * 72.0)
        freq = 185.0 - 55.0 * (t / duration_s)
        s = (
            0.85 * math.sin(2.0 * math.pi * freq * t)
            + 0.15 * math.sin(2.0 * math.pi * (freq * 1.5) * t)
        ) * env
        samples.append(s)
    return normalize_peak(apply_fade(samples, attack_ms=1.5, release_ms=10.0), 0.55)


def synth_countdown() -> list[float]:
    duration_s = 0.090
    n = int(SAMPLE_RATE * duration_s)
    samples = []
    for i in range(n):
        t = i / SAMPLE_RATE
        env = math.exp(-t * 32.0)
        s = (
            0.85 * math.sin(2.0 * math.pi * 587.33 * t)
            + 0.15 * math.sin(2.0 * math.pi * 1174.66 * t)
        ) * env
        samples.append(s)
    return normalize_peak(apply_fade(samples, attack_ms=2.0, release_ms=14.0), 0.70)


def synth_ui_click() -> list[float]:
    duration_s = 0.022
    n = int(SAMPLE_RATE * duration_s)
    samples = []
    for i in range(n):
        t = i / SAMPLE_RATE
        env = math.exp(-t * 210.0)
        s = (
            0.65 * math.sin(2.0 * math.pi * 1950.0 * t)
            + 0.35 * math.sin(2.0 * math.pi * 920.0 * t)
        ) * env
        samples.append(s)
    return normalize_peak(apply_fade(samples, attack_ms=0.6, release_ms=5.0), 0.50)


def main() -> int:
    repo_root = Path(__file__).resolve().parent.parent
    out_dir = repo_root / "assets" / "audio"
    cues = {
        "hit.wav": synth_hit(),
        "kill.wav": synth_kill(),
        "miss.wav": synth_miss(),
        "countdown.wav": synth_countdown(),
        "ui_click.wav": synth_ui_click(),
    }
    for filename, samples in cues.items():
        dst = out_dir / filename
        write_wav(dst, samples)
        peak = max(abs(s) for s in samples)
        print(f"[OK] {dst.relative_to(repo_root)} ({len(samples)} frames, peak={peak:.3f})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
