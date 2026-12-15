# Winnowing-basket instrument: Bela project

C++ for the Bela Gem Stereo. The grain in a bamboo basket (peanuts since
12-07, rice before) is the only sound source; the Bela turns the two piezos into five voices, steered by the
motion sensor and the foot pedal (hold = sustain, tap = loop).

| Voice | You do | You hear |
| --- | --- | --- |
| Dry rice | tosses, shakes, gentle handling | the piezos as they are: base left, wall right. It steps aside for the rain as you swirl harder, and while the pedal is held (`dryDuck` in Settings.h, since 11-29) |
| Rain | any movement: a swirl or a shake, even a slight one (since 12-07; only a swirl before, `rainOnAnyMotion`) | the rice ringing on the five ngũ cung notes; tilt picks the lead note |
| Rain tail | after any rain (since 12-07, `rainTail`) | the same five notes as pure tones, fading over 30 s after you stop, like a synth's long release; notes from earlier tilts keep ringing under the new one. Goes into the loop with everything else (`rainTailInLoop`) |
| Shaker | shake | the rice's high end, panned with a left–right shake, nearer/brighter or further/darker with a front–back one. With peanuts (little high end) it sits about 28 dB under the mix while shaking, so the pan and brightness are barely heard (measured 12-15 on a replayed take); raise `shakerLevel` to bring it out |
| Beat | toss and catch | the catch's thump rung into a kick or snare; a higher toss is a bigger hit |
| Hold | pedal held (longer than 0.3 s) | rings last 5 s instead of 0.8 s, and the last 1.5 s freezes into a grain cloud that rings through the notes |
| Loop | pedal tapped (shorter than 0.3 s) | the bar you just played repeats at the set tempo (`loopTempo`, `loopBars`); each later tap adds the bar you just played on top, and a double tap clears it (overdub since 12-06; the loop since 11-29, `Looper.h`) |

**The loop.** The Bela keeps the last few seconds of everything it plays
(except the loop). A tap loops the bar that ended when your foot went
down, so the loop is the past delayed by exactly one bar: it stays in time
with what you played however early or late you tap, and the tap only
places the seam (a 10 ms crossfade). The loop is heard once your foot is
up, so tap a 16th or so BEFORE the "1": a tap on the 1 itself misses the
first repeat's 1. Since 12-06 every later tap overdubs: the bar you just
played (heard alongside the loop) is added on top as a new layer, in time
with the loop, so a percussion line can be built up layer by layer. A
double tap (the second press within 0.4 s, `doubleTapTime`) fades the
loop out at once and forgets every layer; the next tap starts a new loop.
Layers stack at full level, and the output soft-clips if they pile up.
`loopOverdub = false` brings back the 11-29 way: another tap stops the
loop where it started in the bar. A hold still works over a playing loop.
Set `looper = false` to make every press a hold again, with no 0.3 s wait.
Offline demo: `offline/looper_demo.cpp`.

Holding still for about a second lets the held sound settle. Swirl and
shake crossfade by how round the motion is, so a change of gesture blends.

**Status:** performed at the IDMT concert on 8 December 2026 with the full
hardware: two buffered piezos, the motion sensor over a 2 m Cat5e cable,
and the foot pedal (Bela Gem, Bookworm image). It builds with no warnings.
The thresholds were tuned by playing and by replaying recorded takes
offline (`offline/take_replay.cpp`).

## Files

| File | What it does |
| --- | --- |
| `render.cpp` | `setup()`, `render()`, `cleanup()`; reads the inputs and mixes the five voices |
| `Settings.h` | every number to tune: pins, thresholds, notes, levels, times |
| `Gestures.h` | swirl vs shake, shake direction, tilt note, holding still, throw |
| `MotionSensor.h` | reads the MPU-6050 over I²C (finds the bus by itself) |
| `Resonator.h` | the two-pole resonator, `y[n] = g x[n] + 2r cos(w) y[n-1] - r² y[n-2]`, and the 5-note bank |
| `RainBank.h` | the rain's 5 notes as feedback combs (note + harmonics, the default since 11-24) or as the resonators (`rainSound`) |
| `GrainCloud.h` | the grain cloud that freezes while the pedal is held |
| `Looper.h` | the loop, and `PedalTaps`, which tells a tap from a hold |
| `CatchDrums.h` | kick and snare made from the catch's thump |
| `DspTools.h` | smoothers, fades, one-pole filters, the steep high-pass (`SteepHighPass`, for the hum cut), the pedal debouncer, random numbers |
| `BurstRepair.h` | removes the motion sensor's buzz: rebuilds the 1.2 ms after each sensor read from the sound around it, and so delays the piezos by 1.9 ms (`burstRepair`, since 12-03) |
| `Recorder.h` | records each run to WAV takes in the project folder (`recordToFile`) |
| `SensorLog.h` | logs the motion sensor, gestures, pedal and catches with each take (`logSensors`) |

The motion sensor is read 100 times a second in a Bela auxiliary task, not
in `render()`, because an I²C read takes about half a millisecond.

## Put it on the Bela

1. Connect the Bela by USB and open the IDE at `http://bela.local`.
2. Create a new project called `basket`, choosing the C++ template.
3. Delete its `render.cpp`, then drag all thirteen files above into the
   project's file list (this README is optional).
4. Press Build & Run. The console should print either
   `Motion sensor found on I2C bus N` or `No motion sensor found ...`.

To run it without the laptop: in the IDE's settings, set "Run project on
boot" to `basket`, then power the Bela from any USB supply.

## Bench test, in the build order

Each step adds one part. The console prints readings twice a second
(`printReadings` in `Settings.h` turns this off).

**1. Bela and motion sensor.** Plug the GY-521 into the Qwiic socket and
restart the project.

- The console says `Motion sensor found on I2C bus N`. You can put `N` in
  `imuBus` to skip the scan.
- Hold the basket flat and still when you press Run: the first half
  second levels the sensor (`levelAtStart`), so it can be mounted any way
  up. The console prints `Levelled the motion sensor ...`, and flat then
  shows `gravity z` about `+1.00`.
- Lean toward the side you'll call 12 o'clock and read `raw lean`. Put that
  number in `twelveOClockAngle`, then build again.
- Now flat shows `note Hò`. Leaning past about 12° toward 12h, 3h, 6h and
  9h shows Xự, Xang, Xê and Cống.

**2. One piezo, straight in through 10 kΩ (4.7 kΩ also works), on LINE IN
left.** Scratch it
with rice. The `input peak` reading should sit between about 0.05 and 0.5;
change `inputGain` if not. Swirling the sensor brings in the ringing rain.

**3. Foot pedal on D12.** The console shows `pedal held` while it's down.
If it's the wrong way round, set `pedalInverted = true`. Swirl, press the
pedal and stop: the sound should keep ringing as a drone. Then hold still
for a second and it fades. Then tap it quickly: the console shows
`loop on, 1 layer`, and the last 3 s (one bar at 80 bpm) repeat; tap
again and it says `2 layers`; double-tap for `loop off`. If quick taps
come out as holds, raise `pedalTapTime`.

**4. Toss.** Flick the sensor (or the basket) up and tap the piezo as the
"catch". The console shows `last toss 0.30 s (11 cm)` and you hear a drum.

## Recording takes

With `recordToFile = true` (the default), every run is recorded as a new
take in the project folder, so you can listen back without headphones:

- `take-01-output.wav`: the stereo output, as you'd hear it;
- `take-01-input.wav`: the two piezos untouched (base left, wall right),
  for trying changes offline later;
- `take-01-sensors.csv`: 100 rows a second of the motion sensor (levelled,
  so Z is up), the gestures it sees (tilt, note, motion, roundness, swirl,
  shake, pan, still, throws), the pedal, the loudest raw piezo samples
  and the catches. Its `time_s` column matches the WAV files.

The files are 16-bit WAV, streamed to disk while you play, and finished
when you press Stop (up to 0.4 s of silence is added at the end). Each
minute of both files is about 21 MB, and the Bela has about 1.6 GB free,
so copy takes off and delete old ones now and then.

## How a toss is measured

The sensor stays in your hands with the basket, so it never feels free
fall; only the rice flies. Instead:

1. **Throw:** the sensor feels a sharp upward push (above `throwForce`).
2. **Air time:** the piezos go quiet while the rice is in the air.
3. **Catch:** the first sudden piezo hit after the throw (`catchRatio`
   times the recent level).

The air time t gives the height, h = g t² / 8, which sets the hit size.
Kick and snare take turns; `drumChoice = ByHeight` makes high tosses kicks
instead. The drum starts from the piezo hit, not the sensor, so it lands
on the catch.

## Tuning

| If… | Change (in `Settings.h`) |
| --- | --- |
| A swirl sounds like a shake, or the other way round | `circleStart`, `circleFull`, `gestureWindow` (cover one whole swirl) |
| Rain never gets loud, or is always on full | `rainFullMotion` (smaller = a slighter movement rings fully; 0.15 since 12-07, 1.0 before), then `motionFloor`, `motionFull` |
| The tail is too loud, too quiet, too long | `rainTailLevel` (0.25), `rainTailTime` (30 s); `rainTail = false` turns it off |
| Tilt notes flicker | raise `tiltOn` or lower `tiltOff`; raise `tiltHoldMoving` |
| Tilt is too hard to hold | lower `tiltOn` (and `tiltOff`) |
| Tosses are missed | lower `throwForce`, or lower `catchRatio` / `catchFloor`; in fast rhythms, keep `catchCooldown` at 0 |
| One toss gives two drums (the second ~0.3 s later) | raise `catchCooldown` to 0.2 |
| Drums fire on hard shakes | raise `throwForce` or `throwDominance` |
| Drums are too thin or too distorted | `drumDrive`, `kickRingTime`, `kickEndFrequency` |
| The pedal drone is too short or too long | `heldRingTime`, `settleTime` |
| Taps hold, or holds loop | `pedalTapTime` (0.3 s) |
| Double taps add two layers instead of clearing, or two quick taps clear | `doubleTapTime` (0.4 s) |
| Taps should stop the loop instead of adding layers | `loopOverdub = false` |
| The loop is the wrong length or tempo | `loopTempo`, `loopBeatsPerBar`, `loopBars` |
| Too quiet or too loud overall | `inputGain`, then `masterLevel` (the output soft-clips) |
| A hiss buzz while the basket is still | `burstRepair` must be true; if the block size or sensor reading changed, re-measure `burstSlotStart` / `burstSlotEnd` |
| A low hum while the basket is still | `humCut` (100 Hz, every voice but the catch drums); move the basket away from chargers and mains leads |

## Not in yet

- The reverb for a front–back shake moving away (it only gets darker and
  quieter for now).
- The FSR swell is written but off (`useFsr = false`) until the FSR is
  wired with its 10 kΩ pull-down.
