// Resonator.h
// The two-pole resonator that makes the rice ring on a note:
//
//     y[n] = g x[n] + 2 r cos(w) y[n-1] - r^2 y[n-2]
//
// w is the note's frequency in radians per sample, and r (just under 1)
// sets how long it rings. ResonatorBank holds the five ngũ cung notes.

#pragma once

#include <cmath>
#include "DspTools.h"
#include "Settings.h"

// How the input gain g is chosen.
enum class ResonatorGain {
	// A steady sine at the note comes out at the same level. Used for the
	// drums.
	Peak,
	// Steady noise comes out about as loud as it went in, however long
	// the ring. Used for the rain, so the pedal doesn't make it jump.
	Noise
};

class Resonator {
public:
	void setup(float frequency, float ringTime, float sampleRate,
		ResonatorGain mode) {
		rate = sampleRate;
		gainMode = mode;
		currentRingTime = ringTime;
		radius = radiusFor(ringTime);
		setFrequency(frequency);
	}

	void setFrequency(float frequency) {
		float omega = twoPi * frequency / rate;
		cosOmega = cosf(omega);
		sinOmega = sinf(omega);
		cosTwoOmega = cosf(2.0f * omega);
		updateCoefficients();
	}

	// Time for the ring to fall by 60 dB.
	void setRingTime(float ringTime) {
		float change = fabsf(ringTime - currentRingTime);
		if (change < 0.0001f * currentRingTime) {
			return;
		}
		currentRingTime = ringTime;
		radius = radiusFor(ringTime);
		updateCoefficients();
	}

	float process(float input) {
		// The tiny constant keeps the filter out of denormal numbers
		// (which are slow) once the ring has died away.
		float output = gain * input + feedback1 * previous1
			+ feedback2 * previous2 + 1.0e-18f;
		previous2 = previous1;
		previous1 = output;
		return output;
	}

private:
	// r such that r^(samples in ringTime) = 0.001, which is -60 dB.
	float radiusFor(float ringTime) const {
		return powf(10.0f, -3.0f / (ringTime * rate));
	}

	void updateCoefficients() {
		float radiusSquared = radius * radius;
		feedback1 = 2.0f * radius * cosOmega;
		feedback2 = -radiusSquared;
		if (gainMode == ResonatorGain::Peak) {
			// 1 / |H| at the note, with H the poles alone.
			float distance = 1.0f - 2.0f * radius * cosTwoOmega
				+ radiusSquared;
			gain = (1.0f - radius) * sqrtf(distance);
		} else {
			// Makes the sum of the squared impulse response about 1.
			gain = sinOmega * sqrtf(2.0f * (1.0f - radiusSquared));
		}
	}

	float rate = 44100.0f;
	ResonatorGain gainMode = ResonatorGain::Noise;
	float currentRingTime = 1.0f;
	float radius = 0.0f;
	float cosOmega = 1.0f;
	float sinOmega = 0.0f;
	float cosTwoOmega = 1.0f;
	float gain = 0.0f;
	float feedback1 = 0.0f;
	float feedback2 = 0.0f;
	float previous1 = 0.0f;
	float previous2 = 0.0f;
};

// The five ngũ cung notes, rung together from one input. The tilt picks
// a lead note, which plays louder than the other four.
class ResonatorBank {
public:
	static constexpr int maxNotes = 8;

	void setup(const float* frequencies, int count, float ringTime,
		float sampleRate, float blocksPerSecond) {
		noteCount = count;
		if (noteCount > maxNotes) {
			noteCount = maxNotes;
		}
		for (int note = 0; note < noteCount; note++) {
			resonators[note].setup(frequencies[note], ringTime,
				sampleRate, ResonatorGain::Noise);
			noteLevels[note].setup(config::noteResponse,
				config::noteResponse, blocksPerSecond, 1.0f);
			levels[note] = 1.0f;
		}
	}

	// Call once per block.
	void setRingTime(float ringTime) {
		for (int note = 0; note < noteCount; note++) {
			resonators[note].setRingTime(ringTime);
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
			sum += levels[note] * resonators[note].process(input);
		}
		return sum;
	}

private:
	int noteCount = 0;
	Resonator resonators[maxNotes];
	Smoother noteLevels[maxNotes];
	float levels[maxNotes] = {};
};
