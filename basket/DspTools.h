// DspTools.h
// Small building blocks used by the other files: limits, smoothers,
// one-pole filters, a steep high-pass, a pedal debouncer and a random
// number generator that is safe to call in the audio thread.

#pragma once

#include <cmath>
#include <cstdint>

constexpr float pi = 3.14159265358979f;
constexpr float twoPi = 2.0f * pi;

// Keeps a value between a lower and an upper limit.
inline float clampValue(float value, float low, float high) {
	if (value < low) {
		return low;
	}
	if (value > high) {
		return high;
	}
	return value;
}

// 0 below start, 1 above end, and a smooth S-curve in between.
inline float smoothStep(float start, float end, float value) {
	float position = clampValue((value - start) / (end - start), 0.0f, 1.0f);
	return position * position * (3.0f - 2.0f * position);
}

// Wraps an angle in degrees into the range 0 to 360.
inline float wrapDegrees(float angle) {
	float wrapped = fmodf(angle, 360.0f);
	if (wrapped < 0.0f) {
		wrapped += 360.0f;
	}
	// Adding 0 turns -0 into 0, so the printout never shows "-0".
	return wrapped + 0.0f;
}

// How far apart two angles are, in degrees (0 to 180).
inline float angleBetween(float first, float second) {
	float difference = wrapDegrees(first - second);
	if (difference > 180.0f) {
		difference = 360.0f - difference;
	}
	return difference;
}

// Coefficient for a one-pole smoother that covers about 63% of a jump in
// `seconds`, when it is updated `updatesPerSecond` times a second.
inline float smoothingCoefficient(float seconds, float updatesPerSecond) {
	if (seconds <= 0.0f) {
		return 1.0f;
	}
	return 1.0f - expf(-1.0f / (seconds * updatesPerSecond));
}

// Moves smoothly toward a target, with separate times for rising and
// falling. Fed with the size of a signal, it is an envelope follower.
class Smoother {
public:
	void setup(float riseTime, float fallTime, float updatesPerSecond,
		float startValue) {
		riseCoefficient = smoothingCoefficient(riseTime, updatesPerSecond);
		fallCoefficient = smoothingCoefficient(fallTime, updatesPerSecond);
		value = startValue;
	}

	float process(float target) {
		float coefficient = fallCoefficient;
		if (target > value) {
			coefficient = riseCoefficient;
		}
		value += coefficient * (target - value);
		return value;
	}

	float current() const {
		return value;
	}

private:
	float value = 0.0f;
	float riseCoefficient = 1.0f;
	float fallCoefficient = 1.0f;
};

// Fades in a straight line between 0 and 1, taking riseTime to fade all
// the way in and fallTime to fade all the way out. Unlike Smoother, it
// really reaches 0, so a faded-out voice can stop.
class LinearFade {
public:
	void setup(float riseTime, float fallTime, float updatesPerSecond,
		float startValue) {
		riseStep = stepFor(riseTime, updatesPerSecond);
		fallStep = stepFor(fallTime, updatesPerSecond);
		value = startValue;
	}

	float process(float target) {
		if (target > value) {
			value = fminf(value + riseStep, target);
		} else {
			value = fmaxf(value - fallStep, target);
		}
		return value;
	}

private:
	static float stepFor(float seconds, float updatesPerSecond) {
		if (seconds <= 0.0f) {
			return 1.0f;
		}
		return 1.0f / (seconds * updatesPerSecond);
	}

	float value = 0.0f;
	float riseStep = 1.0f;
	float fallStep = 1.0f;
};

// First-order low-pass filter: lets through what is below the cutoff.
class LowPass {
public:
	void setup(float cutoff, float sampleRate) {
		rate = sampleRate;
		setCutoff(cutoff);
	}

	void setCutoff(float cutoff) {
		coefficient = 1.0f - expf(-twoPi * cutoff / rate);
	}

	float process(float input) {
		state += coefficient * (input - state);
		return state;
	}

private:
	float rate = 44100.0f;
	float coefficient = 1.0f;
	float state = 0.0f;
};

// First-order high-pass filter: removes what is below the cutoff,
// including any DC offset.
class HighPass {
public:
	void setup(float cutoff, float sampleRate) {
		feedback = expf(-twoPi * cutoff / sampleRate);
	}

	float process(float input) {
		float output = feedback * (previousOutput + input - previousInput);
		previousInput = input;
		previousOutput = output;
		return output;
	}

private:
	float feedback = 0.0f;
	float previousInput = 0.0f;
	float previousOutput = 0.0f;
};

// Fourth-order high-pass filter (Butterworth), much steeper than
// HighPass: an octave below the cutoff comes down 24 dB, and from an
// octave above it nothing changes. Two second-order sections in a row.
class SteepHighPass {
public:
	void setup(float cutoff, float sampleRate) {
		// These two Q values make the pair a Butterworth filter.
		first.setup(cutoff, 0.5412f, sampleRate);
		second.setup(cutoff, 1.3066f, sampleRate);
	}

	float process(float input) {
		return second.process(first.process(input));
	}

private:
	// One second-order high-pass (the Audio EQ Cookbook's).
	class Section {
	public:
		void setup(float cutoff, float q, float sampleRate) {
			float angle = twoPi * cutoff / sampleRate;
			float cosine = cosf(angle);
			float alpha = sinf(angle) / (2.0f * q);
			float scale = 1.0f / (1.0f + alpha);
			inputWeight = 0.5f * (1.0f + cosine) * scale;
			outputWeight1 = 2.0f * cosine * scale;
			outputWeight2 = -(1.0f - alpha) * scale;
		}

		float process(float input) {
			float output = inputWeight
				* (input - 2.0f * inputBefore1 + inputBefore2)
				+ outputWeight1 * outputBefore1
				+ outputWeight2 * outputBefore2;
			inputBefore2 = inputBefore1;
			inputBefore1 = input;
			outputBefore2 = outputBefore1;
			outputBefore1 = output;
			return output;
		}

	private:
		float inputWeight = 0.0f;
		float outputWeight1 = 0.0f;
		float outputWeight2 = 0.0f;
		float inputBefore1 = 0.0f;
		float inputBefore2 = 0.0f;
		float outputBefore1 = 0.0f;
		float outputBefore2 = 0.0f;
	};

	Section first;
	Section second;
};

// Accepts a change of a switch only after it has held for a number of
// readings in a row, so a bouncing contact doesn't flicker.
class Debouncer {
public:
	void setup(int readingsNeeded) {
		needed = readingsNeeded;
	}

	bool process(bool reading) {
		if (reading == stableState) {
			count = 0;
			return stableState;
		}
		count++;
		if (count >= needed) {
			stableState = reading;
			count = 0;
		}
		return stableState;
	}

private:
	int needed = 1;
	int count = 0;
	bool stableState = false;
};

// Xorshift random numbers: fast, and safe in the audio thread (unlike
// rand(), which can lock).
class RandomNumbers {
public:
	// A number from 0 up to, but not including, 1.
	float next() {
		state ^= state << 13;
		state ^= state >> 17;
		state ^= state << 5;
		return float(state >> 8) * (1.0f / 16777216.0f);
	}

private:
	uint32_t state = 2463534242u;
};
