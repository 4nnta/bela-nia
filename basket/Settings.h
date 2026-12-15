// Settings.h
// Every number worth tuning while you play the basket, in one place.
// Times are in seconds and levels are linear gains (1.0 = unchanged),
// unless a comment says otherwise.

#pragma once

namespace config {

// ---------------------------------------------------------------------------
// Wiring
// ---------------------------------------------------------------------------

// Piezo A (under the base) arrives on LINE IN left.
constexpr int piezoBaseChannel = 0;

// Piezo B (on the wall at 12 o'clock) arrives on LINE IN right.
constexpr int piezoWallChannel = 1;

// The foot pedal is on digital pin D12, with a 10 kOhm pull-down.
constexpr int pedalPin = 12;

// Set to true if the console says "pedal held" while your foot is off it.
constexpr bool pedalInverted = false;

// Pedal contacts bounce, so ignore changes shorter than this.
constexpr float pedalDebounceTime = 0.015f;

// The FSR is on analog input A0. Keep this false until the FSR and its
// 10 kOhm pull-down are wired, or the floating input swells the sound.
constexpr bool useFsr = false;
constexpr int fsrChannel = 0;

// The FSR reading (0 to 1) that counts as a full squeeze.
constexpr float fsrFullScale = 0.8f;

// ---------------------------------------------------------------------------
// Motion sensor (MPU-6050 on the GY-521 board)
// ---------------------------------------------------------------------------

// I2C address with the board's AD0 pin low.
constexpr int imuAddress = 0x68;

// I2C bus number. -1 scans buses 0 to 5 and uses the first one with the
// sensor. The console prints the bus it found; you can put it here.
constexpr int imuBus = -1;

// Sensor readings per second.
constexpr float imuRate = 100.0f;

// Level the sensor from the first half second of each run: hold the
// basket flat and still when you press Run. This works however the sensor
// is mounted (flat, or standing up on the breadboard). Set it to false
// only if the sensor lies flat, chip side up (or down: imuUpsideDown).
constexpr bool levelAtStart = true;
constexpr float levelTime = 0.5f;

// Only used when levelAtStart is false. Set to true if the sensor is
// mounted chip side down. With the basket flat, "gravity z" in the
// console should read about +1.00.
constexpr bool imuUpsideDown = false;

// Where 12 o'clock points, in degrees counter-clockwise from the sensor's
// X axis, seen from above. To set it, lean the basket toward 12h and copy
// the "raw lean" angle from the console.
// 264 = measured 7 Dec 2026 (take 02, 13-22 s, leaning toward the wall
// piezo); it also puts every tilt in take 01 within 16 degrees of its note.
constexpr float twelveOClockAngle = 264.0f;

// Print the readings to the IDE console twice a second.
constexpr bool printReadings = true;

// Record every run to WAV files in the project folder, to listen back on a
// computer. Each run is a new take (take-01, take-02, ...): the output as
// you'd hear it, and the two piezos untouched. Copy the takes off the Bela
// and delete old ones now and then: a minute of both files is about 21 MB.
constexpr bool recordToFile = true;

// With each take, also log the motion sensor, the gestures it sees, the
// pedal, tosses and catches, 100 rows a second, to take-NN-sensors.csv.
// Its time column matches the WAV files. About 1 MB a minute.
constexpr bool logSensors = true;

// ---------------------------------------------------------------------------
// Gestures
// ---------------------------------------------------------------------------

// Sideways motion is traced over this window to tell a circle (swirl)
// from a line (shake). It should cover one whole swirl.
constexpr float gestureWindow = 0.6f;

// Gravity, and so the tilt, is the sensor reading smoothed over this time.
constexpr float gravitySmoothing = 0.7f;

// Sideways movement (RMS, in g) that counts as no movement, and as moving
// as hard as you will.
constexpr float motionFloor = 0.05f;
constexpr float motionFull = 0.6f;

// Roundness runs from 0 (a line, shake) to 1 (a circle, swirl). The shake
// voice starts handing over to the swirl voice at circleStart and has
// handed over fully by circleFull.
constexpr float circleStart = 0.2f;
constexpr float circleFull = 0.5f;

// Lean past tiltOn degrees to pick a compass note. Come back under tiltOff
// to return to the home note. The gap between them stops flicker.
constexpr float tiltOn = 12.0f;
constexpr float tiltOff = 8.0f;

// A new tilt note must hold this long before it sounds: a short time when
// the basket is calm, a longer time while it moves.
constexpr float tiltHoldCalm = 0.2f;
constexpr float tiltHoldMoving = 0.6f;

// Motion amount (0 to 1) under which the basket counts as calm.
constexpr float calmMotion = 0.3f;

// Holding still: motion under stillMotion and rotation under
// stillRotation (degrees per second) for stillTime lets the sound settle.
constexpr float stillMotion = 0.03f;
constexpr float stillRotation = 15.0f;
constexpr float stillTime = 1.0f;

// ---------------------------------------------------------------------------
// Toss and catch
// ---------------------------------------------------------------------------

// A throw is an upward push on the basket stronger than this, in g on top
// of gravity, and stronger than throwDominance times any sideways push.
constexpr float throwForce = 0.7f;
constexpr float throwDominance = 1.0f;

// Ignore further throws for this long after one.
constexpr float throwCooldown = 0.35f;

// After a throw, a piezo hit counts as the catch only between these air
// times. Real tosses stay up 0.15-0.5 s (takes 10-12); 0.7 s is a 60 cm
// toss, and a shorter wait means fewer stray hits taken for a catch.
constexpr float shortestAirTime = 0.10f;
constexpr float longestAirTime = 0.7f;

// The catch is a piezo hit catchRatio times louder than the recent level,
// and louder than catchFloor.
constexpr float catchRatio = 3.0f;
constexpr float catchFloor = 0.02f;

// Ignore throws this soon after a catch. 0 (since 3 Dec, Phong's pick):
// in rhythmic tossing the next toss starts at the catch itself or 0.2 s
// after it, and the old 0.3 s ignored every other toss (13 drums missed
// in take 12). The cost: after a slow, hard toss, rice bouncing off the
// catch can land ~0.3 s later as a second, smaller drum. Set 0.2 to stop
// that and still keep tosses that start 0.2 s or more after a catch.
constexpr float catchCooldown = 0.0f;

// A toss this high, in metres, gives the biggest hit (h = g t^2 / 8).
constexpr float fullHitHeight = 0.25f;

// How kick and snare are picked: take turns, or by height (high = kick).
enum class DrumChoice { Alternate, ByHeight };
constexpr DrumChoice drumChoice = DrumChoice::Alternate;
constexpr float kickHeight = 0.12f;

// ---------------------------------------------------------------------------
// Notes
// ---------------------------------------------------------------------------

// Ngũ cung notes from Ngô and Phan (2016), in cents above Hò:
// Hò, Xự, Xang, Xê, Cống. Index 0 sounds when the basket is flat,
// 1 to 4 when you lean toward 12h, 3h, 6h and 9h.
constexpr int noteCount = 5;
constexpr float noteCents[noteCount] = {
	0.0f, 171.0f, 514.0f, 685.0f, 887.0f
};
constexpr float hoFrequency = 261.6f;

// The wall piezo rings this many times higher than the base piezo.
constexpr float wallOctave = 2.0f;

// How the rain rings. Combs ring on each note and its harmonics, so the
// rice keeps its grit (the sound picked on 11-17); Resonators ring on the
// notes alone, a smoother pad.
enum class RainSound { Combs, Resonators };
constexpr RainSound rainSound = RainSound::Combs;

// Combs: how long they ring without the pedal (the pedal still gives
// heldRingTime), and how bright the ringing harmonics are, in Hz.
constexpr float combRingTime = 0.3f;
constexpr float combBrightness = 5000.0f;

// How long the rain rings (time to fall by 60 dB), normally (Resonators
// only; Combs use combRingTime) and with the pedal held.
constexpr float ringTime = 0.8f;
constexpr float heldRingTime = 5.0f;

// Level of the other four notes beside the tilt's lead note.
constexpr float otherNotesLevel = 0.35f;

// What sets the rain going. With rainOnAnyMotion, any movement of the
// basket rings the notes, a shake as well as a swirl; without it, only a
// swirl does (the design until 12-07). The rain is at full strength once
// the movement reaches rainFullMotion on the 0-to-1 motion scale
// (motionFloor to motionFull), so a smaller value is more sensitive:
// 1.0 = the old mapping, where only the hardest swirl rang fully.
// 12-07, Phong: "extremely sensitive where just a slight shake make a
// harmonic sound".
constexpr bool rainOnAnyMotion = true;
constexpr float rainFullMotion = 0.15f;

// The rain's long tail: the same five notes as pure tones, rung by the
// same rice, that fade over rainTailTime (time to fall by 60 dB) after
// the rice stops, like a synth's long release. It plays on top of the
// short, gritty rain, at rainTailLevel of its level. Holding still and
// the pedal leave it alone. 12-07, Phong: "30s decay like the synth I made
// in ableton".
constexpr bool rainTail = true;
constexpr float rainTailTime = 30.0f;
constexpr float rainTailLevel = 0.25f;

// With rainTailInLoop the tail goes into the loop like every other voice,
// so a looped bar carries its ringing (12-07, Phong: "the percussion
// carries some harmonics of the comb filter + decay, and we love how it
// sounds"). The loop then repeats that bar's slice of the tail, so its
// level steps back up at each seam by as much as it faded in the bar.
// false adds the tail after the loop instead.
constexpr bool rainTailInLoop = true;

// ---------------------------------------------------------------------------
// Levels
// ---------------------------------------------------------------------------

// The project's audio input gain (IDE settings) is 0 dB, down from
// 10 dB, so the slow swing from handling the basket can't clip the
// inputs. This puts the 10 dB back in software (3.16 = +10 dB), after
// the inputs, so every level sounds the same as before.
constexpr float inputGain = 3.16f;
constexpr float dryLevel = 0.5f;
constexpr float rainLevel = 0.6f;
constexpr float hissLevel = 0.3f;
constexpr float shakerLevel = 0.8f;
constexpr float cloudLevel = 0.5f;
constexpr float drumLevel = 0.9f;
constexpr float masterLevel = 0.8f;

// How much of each piezo leaks into the other side, so the dry rice is not
// hard-panned.
constexpr float dryCrossfeed = 0.3f;

// The dry rice steps aside for the rain. It fades out as the swirl rises
// from dryDuckStart to dryDuckFull, and while the pedal is down (at the
// grain cloud's speed). Tosses and shakes hardly swirl, so they keep the
// full dry rice. Live, the audience hears the real rice from the basket
// anyway. Without the motion sensor only the pedal moves it. Set dryDuck
// to false to keep the dry rice under everything (as before 11-29).
// Tune the two swirl levels from a real take: the sensor log's swirl
// column shows what your swirls reach.
constexpr bool dryDuck = true;
constexpr float dryDuckStart = 0.1f;
constexpr float dryDuckFull = 0.4f;

// Rain level when no motion sensor is found (so the bench test still
// rings).
constexpr float noSensorRain = 0.6f;

// How much a full squeeze of the FSR adds to the held sound (1.5 = +150%).
constexpr float gripSwell = 1.5f;

// ---------------------------------------------------------------------------
// Tone
// ---------------------------------------------------------------------------

// Cut rumble and DC below this on both piezos, in Hz.
constexpr float inputHighPass = 30.0f;

// Mains hum and handling rumble: a steep cut below humHighPass (Hz) on
// every voice except the catch and its drums, which keep the thump's low
// end for the kick. At 100 Hz the 50 Hz hum comes down 24 dB and the
// notes (262 Hz up) are untouched. Measured on take 10 (3 Dec): 50 Hz at
// -53 dBFS with the basket on the table, from something mains-powered
// nearby. Set humCut to false to hear the full low end everywhere.
constexpr bool humCut = true;
constexpr float humHighPass = 100.0f;

// Sensor buzz repair (BurstRepair.h). Each motion-sensor reading leaks a
// burst of hiss about 1 ms long into both piezos, through the cable. The
// repair rebuilds those frames from the sound around them, and delays the
// piezos by 1.9 ms to do it. Only while the sensor is found. Set it to
// false to hear the inputs as they arrive.
constexpr bool burstRepair = true;
// The slot rebuilt after each reading, in frames from the start of the
// block that schedules it. Measured on takes 07-09 (2 Dec), 16-frame
// blocks: re-measure if the block size or the sensor reading changes.
constexpr int burstSlotStart = 32;
constexpr int burstSlotEnd = 84;
// The predictor: how many past frames it weighs, and how many frames
// before the slot it learns the sound from (441 = 10 ms).
constexpr int burstPredictorOrder = 32;
constexpr int burstContextFrames = 441;

// The rain's hiss runs from dull (still) to bright (hard swirl), in Hz.
constexpr float hissDullCutoff = 1500.0f;
constexpr float hissBrightCutoff = 10000.0f;

// The shaker is the rice's high end, above shakerHighPass (Hz). Toward you
// it is bright, away from you darker and quieter.
constexpr float shakerHighPass = 2500.0f;
constexpr float shakerNearCutoff = 12000.0f;
constexpr float shakerFarCutoff = 2500.0f;
constexpr float shakerFarLevel = 0.55f;

// ---------------------------------------------------------------------------
// Hold (the grain cloud while the pedal is down)
// ---------------------------------------------------------------------------

constexpr float grainShortest = 0.05f;
constexpr float grainLongest = 0.10f;
constexpr float grainsPerSecond = 60.0f;

// The cloud is made from the last cloudMemory seconds before the pedal.
constexpr float cloudMemory = 1.5f;

constexpr float cloudFadeIn = 0.25f;
constexpr float cloudFadeOut = 1.5f;

// Holding still fades the held sound out over this time.
constexpr float settleTime = 2.0f;

// ---------------------------------------------------------------------------
// Loop (tap the pedal)
// ---------------------------------------------------------------------------

// A tap (a press shorter than pedalTapTime) loops the bars you just
// played; a longer press is the hold, which now starts pedalTapTime after
// the press. Set looper to false to make every press a hold again, at once.
constexpr bool looper = true;
// 0.3 s, not 0.2: a relaxed tap in take 12 lasted 0.21 s and became a
// hold. Real holds so far last 1.7 s or more.
constexpr float pedalTapTime = 0.3f;

// The loop is always loopBars bars at loopTempo (beats per minute), so it
// keeps time with a bandmate at the same tempo. At 80 bpm in 4/4 a bar
// is 3 s (it was 120 bpm, 2 s, until 12-05). Tap just before the "1"
// after the bar you want: it repeats from your tap, in time with what you
// played.
constexpr float loopTempo = 80.0f;
constexpr int loopBeatsPerBar = 4;
constexpr int loopBars = 1;

// Overdub (since 12-06): every tap adds the bar you just played on top of
// the loop (the first tap starts it), so a percussion line can be built
// up layer by layer; a double tap clears it. Set to false for the 11-29
// way: a tap starts the loop, the next tap stops it at its next bar line.
constexpr bool loopOverdub = true;
// A double tap: the second press comes within this long after the first
// tap's foot comes up. Raise it if double taps come out as two layers;
// lower it if two quick single taps clear the loop.
constexpr float doubleTapTime = 0.4f;

// The loop's level (1 = as loud as when you played it).
constexpr float loopLevel = 1.0f;

// The fades where the loop's end meets its start, and as it starts and
// stops, so none of them click.
constexpr float loopFade = 0.01f;

// ---------------------------------------------------------------------------
// Beat (the catch's thump through low resonators)
// ---------------------------------------------------------------------------

// The kick's note falls from kickStartFrequency to kickEndFrequency (Hz),
// most of the way in kickSweepTime, like a drum head.
constexpr float kickStartFrequency = 110.0f;
constexpr float kickEndFrequency = 48.0f;
constexpr float kickSweepTime = 0.04f;
constexpr float kickRingTime = 0.4f;

// Only the thump's low end (below this, in Hz) feeds the kick.
constexpr float kickInputCutoff = 250.0f;

// The snare's two body notes, in Hz.
constexpr float snareLowFrequency = 185.0f;
constexpr float snareHighFrequency = 330.0f;
constexpr float snareRingTime = 0.15f;

// The rice settling after the catch is the snare's rattle: the piezo
// above rattleHighPass (Hz), fading over snareRattleTime.
constexpr float rattleHighPass = 1000.0f;
constexpr float snareRattleTime = 0.15f;
constexpr float rattleLevel = 0.5f;

// How long the catch's thump keeps feeding the drums.
constexpr float thumpGateTime = 0.04f;

// Drive into the drums' soft clip. Higher is punchier and more distorted.
constexpr float drumDrive = 4.0f;

// ---------------------------------------------------------------------------
// Response times (how quickly the sound follows the gestures)
// ---------------------------------------------------------------------------

constexpr float swirlRise = 0.08f;
constexpr float swirlFall = 0.25f;
constexpr float shakeRise = 0.02f;
constexpr float shakeFall = 0.08f;
constexpr float panResponse = 0.015f;
constexpr float directionResponse = 0.1f;
constexpr float noteResponse = 0.15f;
constexpr float ringTimeRise = 0.08f;
constexpr float ringTimeFall = 0.3f;
constexpr float gripResponse = 0.05f;

}
