// GrainCloud.h
// A grain cloud over the last moments of rice sound. Short grains
// (50 to 100 ms, each faded in and out) are replayed from random points in
// the recent past. While frozen, recording stops and the grains keep
// replaying the frozen moment, which turns it into a still cloud.

#pragma once

#include <cmath>
#include <vector>
#include "DspTools.h"
#include "Settings.h"

class GrainCloud {
public:
	// Allocates the recording, so call it from setup(), not render().
	void setup(float sampleRate) {
		rate = sampleRate;
		float bufferSeconds = config::cloudMemory + config::grainLongest
			+ 0.1f;
		buffer.assign(int(bufferSeconds * rate), 0.0f);
		for (int index = 0; index < windowSize; index++) {
			float phase = float(index) / float(windowSize - 1);
			window[index] = 0.5f - 0.5f * cosf(twoPi * phase);
		}
		spacing = rate / config::grainsPerSecond;
		// Grains overlap, so scale the sum to stay near the input level.
		float averageLength = 0.5f
			* (config::grainShortest + config::grainLongest);
		float overlap = config::grainsPerSecond * averageLength;
		outputScale = 1.0f / sqrtf(fmaxf(overlap, 1.0f));
	}

	void setFrozen(bool shouldFreeze) {
		frozen = shouldFreeze;
	}

	void write(float input) {
		if (frozen) {
			return;
		}
		buffer[writeIndex] = input;
		writeIndex++;
		if (writeIndex >= int(buffer.size())) {
			writeIndex = 0;
		}
	}

	void process(float& left, float& right) {
		samplesToNextGrain -= 1.0f;
		if (samplesToNextGrain <= 0.0f) {
			startGrain();
			samplesToNextGrain += spacing * (0.5f + random.next());
		}
		left = 0.0f;
		right = 0.0f;
		int size = int(buffer.size());
		for (int index = 0; index < maxGrains; index++) {
			Grain& grain = grains[index];
			if (!grain.active) {
				continue;
			}
			int windowIndex = grain.age * (windowSize - 1) / grain.length;
			float sample = buffer[grain.readIndex] * window[windowIndex];
			left += grain.leftGain * sample;
			right += grain.rightGain * sample;
			grain.readIndex++;
			if (grain.readIndex >= size) {
				grain.readIndex = 0;
			}
			grain.age++;
			if (grain.age >= grain.length) {
				grain.active = false;
			}
		}
		left *= outputScale;
		right *= outputScale;
	}

private:
	struct Grain {
		bool active = false;
		int readIndex = 0;
		int age = 0;
		int length = 1;
		float leftGain = 0.0f;
		float rightGain = 0.0f;
	};

	void startGrain() {
		for (int index = 0; index < maxGrains; index++) {
			Grain& grain = grains[index];
			if (grain.active) {
				continue;
			}
			float lengthSeconds = config::grainShortest + random.next()
				* (config::grainLongest - config::grainShortest);
			grain.length = int(lengthSeconds * rate);
			// Start far enough back that the grain never catches up
			// with the recording.
			int size = int(buffer.size());
			int back = grain.length
				+ int(random.next() * config::cloudMemory * rate);
			if (back > size - 1) {
				back = size - 1;
			}
			grain.readIndex = (writeIndex - back + size) % size;
			grain.age = 0;
			// A random place in the stereo field, at equal power.
			float panAngle = random.next() * 0.5f * pi;
			grain.leftGain = cosf(panAngle);
			grain.rightGain = sinf(panAngle);
			grain.active = true;
			return;
		}
	}

	static constexpr int maxGrains = 16;
	static constexpr int windowSize = 512;

	float rate = 44100.0f;
	std::vector<float> buffer;
	float window[windowSize] = {};
	Grain grains[maxGrains];
	int writeIndex = 0;
	bool frozen = false;
	float spacing = 735.0f;
	float samplesToNextGrain = 0.0f;
	float outputScale = 1.0f;
	RandomNumbers random;
};
