// BurstRepair.h
// Takes the motion sensor's buzz out of the piezo inputs.
//
// Every time the Bela reads the motion sensor (imuRate, 100 times a
// second), the data travelling down the cable leaks into the audio as a
// burst of hiss about 1 ms long. Measured on takes 07, 08 and 09
// (2 Dec), 99% of it lands in the same slot every time: from
// burstSlotStart to burstSlotEnd frames after the start of the block in
// which render() schedules the reading. The rest of each 10 ms is clean.
//
// So only that slot is rebuilt, from the sound around it, the way audio
// restoration removes clicks:
//   - a predictor learns the sound from the burstContextFrames before
//     the slot (linear prediction: each sample as a weighted sum of the
//     burstPredictorOrder samples before it);
//   - it continues the sound forward into the slot from the left, and
//     backward into it from the right;
//   - the two guesses are crossfaded across the slot.
// Outside the slots the input passes through untouched.
//
// To see the far side of a slot, the repair has to hear a little past it
// first, so the piezos come out delayFrames late (84 frames, 1.9 ms).

#pragma once

#include <cmath>
#include "DspTools.h"
#include "Settings.h"

class BurstRepair {
public:
	static constexpr int slotLength =
		config::burstSlotEnd - config::burstSlotStart;
	static constexpr int order = config::burstPredictorOrder;
	static constexpr int contextLength = config::burstContextFrames;
	// The last frame a slot needs is order frames past its end; when it
	// arrives, the slot's first frame must not have been played yet.
	static constexpr int delayFrames = slotLength + order;

	static_assert(slotLength > 0, "burstSlotEnd must be after the start");
	static_assert(contextLength > order, "the context must be longer than "
		"the predictor");

	void setup() {
		for (int index = 0; index < ringSize; index++) {
			ringBase[index] = 0.0f;
			ringWall[index] = 0.0f;
		}
		for (int index = 0; index < contextLength; index++) {
			float phase = (float(index) + 0.5f) / float(contextLength);
			window[index] = 0.5f - 0.5f * cosf(twoPi * phase);
		}
		for (int index = 0; index < slotLength; index++) {
			float phase = (float(index) + 0.5f) / float(slotLength);
			float rise = sinf(0.5f * pi * phase);
			fadeIn[index] = rise * rise;
		}
		frameCount = 0;
		slotCount = 0;
	}

	// Call when a sensor reading is scheduled, before this block's frames
	// go through process(): the slot is counted from the block's start.
	void readingScheduled() {
		if (slotCount == maxSlots) {
			return;
		}
		slotStarts[slotCount] = frameCount + config::burstSlotStart;
		slotCount++;
	}

	// One frame in, one frame out, delayFrames later.
	void process(float inBase, float inWall, float& outBase, float& outWall) {
		ringBase[ringIndex(frameCount)] = inBase;
		ringWall[ringIndex(frameCount)] = inWall;
		// The oldest waiting slot is repaired once it can be seen whole.
		if (slotCount > 0
			&& frameCount == slotStarts[0] + slotLength + order - 1) {
			repairSlot(ringBase, slotStarts[0]);
			repairSlot(ringWall, slotStarts[0]);
			for (int index = 1; index < slotCount; index++) {
				slotStarts[index - 1] = slotStarts[index];
			}
			slotCount--;
		}
		long long playFrame = frameCount - delayFrames;
		if (playFrame >= 0) {
			outBase = ringBase[ringIndex(playFrame)];
			outWall = ringWall[ringIndex(playFrame)];
		} else {
			outBase = 0.0f;
			outWall = 0.0f;
		}
		frameCount++;
	}

private:
	// A power of two, longer than context + slot + order + delay.
	static constexpr int ringSize = 2048;
	static constexpr int maxSlots = 4;

	static_assert(contextLength + slotLength + 2 * order < ringSize,
		"burstContextFrames is too long for the ring");

	static int ringIndex(long long frame) {
		return int(frame & (ringSize - 1));
	}

	// Rebuild ring[slotStart, slotStart + slotLength) in place.
	void repairSlot(float* ring, long long slotStart) {
		// Learn the sound from the context, windowed to soften its edges.
		long long contextStart = slotStart - contextLength;
		if (contextStart < 0) {
			return;
		}
		for (int index = 0; index < contextLength; index++) {
			windowed[index] = window[index]
				* ring[ringIndex(contextStart + index)];
		}
		if (!learnPredictor()) {
			// Silence before the slot: nothing to continue.
			for (int index = 0; index < slotLength; index++) {
				ring[ringIndex(slotStart + index)] = 0.0f;
			}
			return;
		}

		// Forward from the left: history[0] is the sample just before.
		for (int index = 0; index < order; index++) {
			history[index] = ring[ringIndex(slotStart - 1 - index)];
		}
		for (int index = 0; index < slotLength; index++) {
			forward[index] = predictNext();
		}

		// Backward from the right, with the same weights.
		long long slotEnd = slotStart + slotLength;
		for (int index = 0; index < order; index++) {
			history[index] = ring[ringIndex(slotEnd + index)];
		}
		for (int index = slotLength - 1; index >= 0; index--) {
			backward[index] = predictNext();
		}

		for (int index = 0; index < slotLength; index++) {
			ring[ringIndex(slotStart + index)] =
				(1.0f - fadeIn[index]) * forward[index]
				+ fadeIn[index] * backward[index];
		}
	}

	// Weights from the windowed context's autocorrelation (Levinson-
	// Durbin). Returns false if the context is silent.
	bool learnPredictor() {
		double correlation[order + 1];
		for (int lag = 0; lag <= order; lag++) {
			double sum = 0.0;
			for (int index = lag; index < contextLength; index++) {
				sum += double(windowed[index]) * windowed[index - lag];
			}
			correlation[lag] = sum;
		}
		if (correlation[0] < 1.0e-12) {
			return false;
		}
		// A touch of added noise keeps the solution stable.
		correlation[0] *= 1.0001;

		double next[order];
		double error = correlation[0];
		for (int step = 0; step < order; step++) {
			double sum = correlation[step + 1];
			for (int index = 0; index < step; index++) {
				sum -= weights[index] * correlation[step - index];
			}
			double reflection = sum / error;
			for (int index = 0; index < step; index++) {
				next[index] = weights[index]
					- reflection * weights[step - 1 - index];
			}
			next[step] = reflection;
			for (int index = 0; index <= step; index++) {
				weights[index] = next[index];
			}
			error *= 1.0 - reflection * reflection;
			if (error <= 0.0) {
				return false;
			}
		}
		return true;
	}

	// The next sample from the history, which then shifts along by one.
	float predictNext() {
		double sum = 0.0;
		for (int index = 0; index < order; index++) {
			sum += weights[index] * history[index];
		}
		for (int index = order - 1; index > 0; index--) {
			history[index] = history[index - 1];
		}
		history[0] = float(sum);
		return float(sum);
	}

	float ringBase[ringSize];
	float ringWall[ringSize];
	float window[contextLength];
	float windowed[contextLength];
	float fadeIn[slotLength];
	float forward[slotLength];
	float backward[slotLength];
	float history[order];
	double weights[order];
	long long slotStarts[maxSlots];
	int slotCount = 0;
	long long frameCount = 0;
};
