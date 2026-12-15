// RainBank.h
// The rain's five ngũ cung notes, rung by the rice in one of two ways
// (Settings.h, rainSound):
//   Combs       a feedback comb per note: the input plus itself delayed
//               by one period of the note, fed back. It rings on the note
//               AND its harmonics, so the rice keeps its grit while taking
//               on the pitch. The sound picked from the offline tests on
//               2026-11-17 (8-comb-gritty.wav).
//   Resonators  the two-pole ResonatorBank: the notes alone, a smoother
//               pad.

#pragma once

#include <cmath>
#include <vector>
#include "DspTools.h"
#include "Resonator.h"
#include "Settings.h"

class Comb {
public:
	// Allocates the delay line, so call it from setup(), never render().
	void setup(float frequency, float ringTime, float sampleRate) {
		noteFrequency = frequency;
		damping.setup(config::combBrightness, sampleRate);
		// The damping filter delays the loop slightly; shorten the delay
		// by the same amount so the note stays in tune.
		float omega = twoPi * frequency / sampleRate;
		float pole = expf(-twoPi * config::combBrightness / sampleRate);
		float filterDelay = atan2f(pole * sinf(omega),
			1.0f - pole * cosf(omega)) / omega;
		delaySamples = sampleRate / frequency - filterDelay;
		buffer.assign(bufferSize, 0.0f);
		writeIndex = 0;
		currentRingTime = 0.0f;
		setRingTime(ringTime);
	}

	// Time for the ring to fall by 60 dB.
	void setRingTime(float ringTime) {
		float change = fabsf(ringTime - currentRingTime);
		if (change < 0.0001f * ringTime) {
			return;
		}
		currentRingTime = ringTime;
		feedback = powf(0.001f, 1.0f / (ringTime * noteFrequency));
		// Steady noise comes out about as loud as it went in, however
		// long the ring. The gain sits on the input (not the output), so
		// a ring already sounding carries on at the same level when the
		// pedal lengthens it.
		inputGain = sqrtf(1.0f - feedback * feedback);
	}

	float process(float input) {
		float readPosition = float(writeIndex) - delaySamples;
		if (readPosition < 0.0f) {
			readPosition += float(bufferSize);
		}
		int before = int(readPosition);
		int after = (before + 1) % bufferSize;
		float fraction = readPosition - float(before);
		float delayed = buffer[before]
			+ fraction * (buffer[after] - buffer[before]);
		// The tiny constant keeps the loop out of slow denormal numbers.
		float output = inputGain * input
			+ feedback * damping.process(delayed) + 1.0e-18f;
		buffer[writeIndex] = output;
		writeIndex = (writeIndex + 1) % bufferSize;
		return output;
	}

private:
	// 4096 samples of delay reach down to about 11 Hz at 44.1 kHz.
	static constexpr int bufferSize = 4096;
	std::vector<float> buffer;
	LowPass damping;
	float noteFrequency = 261.6f;
	float delaySamples = 100.0f;
	float currentRingTime = 0.0f;
	float feedback = 0.0f;
	float inputGain = 1.0f;
	int writeIndex = 0;
};

// The five notes as combs, with the same lead-note levels as
// ResonatorBank.
class CombBank {
public:
	static constexpr int maxNotes = 8;

	void setup(const float* frequencies, int count, float ringTime,
		float sampleRate, float blocksPerSecond) {
		noteCount = count;
		if (noteCount > maxNotes) {
			noteCount = maxNotes;
		}
		for (int note = 0; note < noteCount; note++) {
			combs[note].setup(frequencies[note], ringTime, sampleRate);
			noteLevels[note].setup(config::noteResponse,
				config::noteResponse, blocksPerSecond, 1.0f);
			levels[note] = 1.0f;
		}
	}

	// Call once per block.
	void setRingTime(float ringTime) {
		for (int note = 0; note < noteCount; note++) {
			combs[note].setRingTime(ringTime);
		}
	}

	// Call once per block: the lead note at full level, the rest at
	// otherLevel. The levels glide, so changing note doesn't click.
	void setLeadNote(int leadNote, float otherLevel) {
		for (int note = 0; note < noteCount; note++) {
			float target = otherLevel;
			if (note == leadNote) {
				target = 1.0f;
			}
			levels[note] = noteLevels[note].process(target);
		}
	}

	float process(float input) {
		float sum = 0.0f;
		for (int note = 0; note < noteCount; note++) {
			sum += levels[note] * combs[note].process(input);
		}
		return sum;
	}

private:
	int noteCount = 0;
	Comb combs[maxNotes];
	Smoother noteLevels[maxNotes];
	float levels[maxNotes] = {};
};

// The rain's long tail (Settings.h, rainTail): the five notes as pure
// tones that keep ringing for rainTailTime after the rice stops, like a
// synth's long release. The lead note's level is applied on the way in,
// not the way out, so a note keeps ringing at its own level after the
// tilt moves on, and the notes overlap like held synth notes. Resonators
// rather than combs: a comb this long would also ring at 0 Hz.
class RainTail {
public:
	static constexpr int maxNotes = 8;

	void setup(const float* frequencies, int count, float sampleRate,
		float blocksPerSecond) {
		noteCount = count;
		if (noteCount > maxNotes) {
			noteCount = maxNotes;
		}
		for (int note = 0; note < noteCount; note++) {
			resonators[note].setup(frequencies[note],
				config::rainTailTime, sampleRate, ResonatorGain::Noise);
			noteLevels[note].setup(config::noteResponse,
				config::noteResponse, blocksPerSecond, 1.0f);
			levels[note] = 1.0f;
		}
	}

	// Call once per block, as for RainBank.
	void setLeadNote(int leadNote, float otherLevel) {
		for (int note = 0; note < noteCount; note++) {
			float target = otherLevel;
			if (note == leadNote) {
				target = 1.0f;
			}
			levels[note] = noteLevels[note].process(target);
		}
	}

	float process(float input) {
		float sum = 0.0f;
		for (int note = 0; note < noteCount; note++) {
			sum += resonators[note].process(levels[note] * input);
		}
		return sum;
	}

private:
	int noteCount = 0;
	Resonator resonators[maxNotes];
	Smoother noteLevels[maxNotes];
	float levels[maxNotes] = {};
};

// Whichever rain sound Settings.h picks, behind one interface.
class RainBank {
public:
	// How long the rain rings without the pedal.
	static float normalRingTime() {
		if (useCombs) {
			return config::combRingTime;
		}
		return config::ringTime;
	}

	static const char* soundName() {
		if (useCombs) {
			return "combs";
		}
		return "resonators";
	}

	void setup(const float* frequencies, int count, float sampleRate,
		float blocksPerSecond) {
		if (useCombs) {
			combs.setup(frequencies, count, normalRingTime(), sampleRate,
				blocksPerSecond);
		} else {
			resonators.setup(frequencies, count, normalRingTime(),
				sampleRate, blocksPerSecond);
		}
	}

	void setRingTime(float ringTime) {
		if (useCombs) {
			combs.setRingTime(ringTime);
		} else {
			resonators.setRingTime(ringTime);
		}
	}

	void setLeadNote(int leadNote, float otherLevel) {
		if (useCombs) {
			combs.setLeadNote(leadNote, otherLevel);
		} else {
			resonators.setLeadNote(leadNote, otherLevel);
		}
	}

	float process(float input) {
		if (useCombs) {
			return combs.process(input);
		}
		return resonators.process(input);
	}

private:
	static constexpr bool useCombs =
		config::rainSound == config::RainSound::Combs;
	CombBank combs;
	ResonatorBank resonators;
};
