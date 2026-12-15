# Nia: a winnowing basket that sings

Nia is a digital musical instrument made from a bamboo winnowing basket
full of grain. Two piezo discs pick up the grain, and a motion sensor
tells a [Bela](https://bela.io) board how to turn that sound into tuned
rain, drums, grain clouds and loops. Nothing is synthesised: every sound
starts as the grain itself.

Vu Tuan Phong Pham, ECS742P Interactive Digital Multimedia Techniques,
Queen Mary University of London, December 2026.

**Website, demo video and paper: https://4nnta.github.io/bela-nia/**

| You do | You hear |
| --- | --- |
| Tilt (flat, 12, 3, 6 or 9 o'clock) | chooses one of five notes of the Vietnamese pentatonic scale (*ngũ cung*): Hò, Xự, Xang, Xê, Cống |
| Any movement | the grain rings on the five notes like tuned rain, with a long tail |
| Shake | a shaker made from the grain's high end, panned with the shake (faint with peanuts, which have little high end: about 28 dB under the mix) |
| Toss and catch | the catch's thump rung into a kick or snare |
| Hold the foot pedal | the notes ring longer and the last moment freezes into a grain cloud |
| Tap the foot pedal | loops the bar you just played; more taps add layers, a double tap clears |

## What is in here

| Folder | What it is |
| --- | --- |
| `basket/` | **The instrument**: the Bela C++ project (`render.cpp` plus headers). Every number to tune is in `Settings.h`. Its README explains the voices, how to put it on the Bela, a bench test in build order, the recorded takes and a tuning table. |
| `tests/piezo-bench-test/` | First hardware test: hear the two piezos in headphones and see them on the Bela scope. |
| `tests/piezo-recorder/` | Records both line inputs to a WAV file on the Bela, for placement tests. |
| `docs/` | The project website (served by GitHub Pages): the story for a general audience, the 2-minute demo video, photos, diagrams, a virtual Nia to play in the browser with real recordings of the instrument (`play.js`, `clips.js`), the laser-cut drum in 3D (`drum-3d.html`) and the paper (PDF). |
| `offline/` | Tools that run on a laptop, using the instrument's own headers. `take_replay.cpp` replays a recorded take (the raw piezos plus the sensor log) through the same audio code, so a change can be heard and compared before it goes on the board. Also: the buzz-repair test, a loop demo, the early rain tests and a practice sample pack renderer. |

## Hardware

- Bela Gem Stereo, on a table, powered over USB.
- Two piezo discs (under the basket and on its wall), each through an
  MCP6002 op-amp buffer with a 10 MΩ input, into LINE IN left and right.
- An MPU-6050 motion sensor (GY-521 board) on the basket, read over I²C
  (Qwiic).
- A 2 m Cat5e cable from the basket to the Bela, carrying the two audio
  lines, I²C and 3.3 V.
- A foot switch on digital pin 12 with a 10 kΩ pull-down.

## Building

**On the Bela:** create a C++ project called `basket` in the Bela IDE
and add every file in `basket/` (details in `basket/README.md`). The test
projects in `tests/` are single `render.cpp` files, added the same way.

**Offline tools:** plain C++17, no libraries. From `offline/`, for example:

```
clang++ -std=c++17 -O2 -I../basket take_replay.cpp -o take_replay
./take_replay take-01-input.wav take-01-sensors.csv out/
```

Each file's header comment gives its own build and run lines.
`practice_samples_finish.py` needs numpy, scipy and soundfile.

## Credits

- Built on the [Bela](https://bela.io) platform: `Bela.h` (the audio
  callback and auxiliary tasks), and the Bela libraries
  `libraries/AudioFile` (recording takes) and `libraries/Scope` (the
  test projects). The motion sensor is read through Linux's `i2c-dev`
  interface.
- The traditional *ngũ cung* tuning follows Ngô Thanh Nhàn and Phan Gia
  Anh Thư, "A Contribution to Teaching Vietnamese Music: Key Notes in
  Context and Pitch Contour Graph", ICESI 2016.
- The C++ code, the offline tools and the analyses were written with the
  help of Claude (Anthropic), an AI assistant. I conceived the instrument
  and its mappings, built the hardware, recorded every take, reviewed the
  code and made every design choice by ear.
- Thanks to Hannah Sophie Owens and Amira Ghourbandi, who played with Nia
  at the IDMT concert on 8 December 2026.
