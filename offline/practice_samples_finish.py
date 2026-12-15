"""Trim, fade and level the raw renders into the practice sample pack.

Usage: practice_samples_finish.py raw-folder pack-folder
(raw-folder = practice_samples' output folder)
Run with: uv run --with numpy --with scipy --with soundfile python3 ...

Each group gets one gain, so its loudest peak sits at -1 dBFS and the
levels inside the group stay as the instrument made them (soft, medium
and hard hits keep their steps).
"""
import os
import sys
import numpy as np
import soundfile
from scipy import signal

RAW = os.path.join(sys.argv[1], "")
PACK = os.path.join(sys.argv[2], "")
PEAK_TARGET_DB = -1.0
NOTES = ["ho", "xu", "xang", "xe", "cong"]

# Group folder -> list of (pack name, raw name, kind).
GROUPS = {"1-notes": [], "2-beat": [], "3-tempered-notes-to-compare": []}
for index, note in enumerate(NOTES):
    number = index + 1
    GROUPS["1-notes"].append(
        (f"{number:02d}-rain-{number}-{note}",
         f"traditional-rain-{number}-{note}", "texture"))
    GROUPS["3-tempered-notes-to-compare"].append(
        (f"{number:02d}-rain-{number}-{note}-tempered",
         f"tempered-rain-{number}-{note}", "texture"))
for index, note in enumerate(NOTES):
    number = index + 1
    GROUPS["1-notes"].append(
        (f"{number + 5:02d}-hold-{number}-{note}",
         f"traditional-hold-{number}-{note}", "texture"))
    GROUPS["3-tempered-notes-to-compare"].append(
        (f"{number + 5:02d}-hold-{number}-{note}-tempered",
         f"tempered-hold-{number}-{note}", "texture"))
GROUPS["1-notes"].append(("11-dry-rice-swirl", "dry-rice-swirl",
                          "texture"))
for index, size in enumerate(["soft", "medium", "hard"]):
    GROUPS["2-beat"].append((f"{index + 1:02d}-kick-{size}",
                             f"kick-A-{size}", "drum"))
for index, size in enumerate(["soft", "medium", "hard"]):
    GROUPS["2-beat"].append((f"{index + 4:02d}-snare-{size}",
                             f"snare-A-{size}", "drum"))
for stroke in range(1, 4):
    GROUPS["2-beat"].append((f"{stroke + 6:02d}-shaker-{stroke}",
                             f"shaker-near-{stroke}", "stroke"))

# Per kind: high-pass (Hz, order), fade in and fade out (seconds).
# Textures lose the handling rumble under 40 Hz; the kick goes down to
# 48 Hz, so the drums only lose what is under 25 Hz.
SHAPING = {
    "texture": (40, 4, 0.010, 0.50),
    "drum": (25, 2, 0.001, 0.30),
    "stroke": (40, 4, 0.002, 0.10),
}


def shape(audio, rate, kind):
    cutoff, order, fade_in, fade_out = SHAPING[kind]
    sos = signal.butter(order, cutoff, "highpass", fs=rate, output="sos")
    audio = signal.sosfilt(sos, audio, axis=0)
    envelope = np.ones(len(audio))
    rise = int(fade_in * rate)
    fall = int(fade_out * rate)
    envelope[:rise] = np.linspace(0, 1, rise) ** 2
    envelope[-fall:] = np.linspace(1, 0, fall) ** 2
    return audio * envelope[:, None]


def main():
    for group, items in GROUPS.items():
        os.makedirs(PACK + group, exist_ok=True)
        shaped = []
        for pack_name, raw_name, kind in items:
            audio, rate = soundfile.read(RAW + raw_name + ".wav",
                                         always_2d=True)
            shaped.append((pack_name, shape(audio, rate, kind), rate))
        loudest = max(np.abs(audio).max() for _, audio, _ in shaped)
        gain = 10 ** (PEAK_TARGET_DB / 20) / loudest
        print(f"{group}: gain {20 * np.log10(gain):+.1f} dB")
        for pack_name, audio, rate in shaped:
            audio = audio * gain
            path = f"{PACK}{group}/{pack_name}.wav"
            soundfile.write(path, audio, rate, subtype="PCM_24")
            peak = 20 * np.log10(np.abs(audio).max())
            rms = 20 * np.log10(np.sqrt(np.mean(audio ** 2)))
            print(f"  {pack_name:34} {len(audio) / rate:5.2f} s  "
                  f"peak {peak:6.1f}  rms {rms:6.1f}")


main()
