// Looper.h
// The loop: tap the pedal, and the bar you just played joins the loop, in
// time.
//
// The loop is always loopBars bars at loopTempo (Settings.h), so it keeps
// time with a bandmate playing at the same tempo. The Bela keeps the last
// few seconds of everything it plays, except the loop itself.
//
// Overdub (loopOverdub, the default since 12-06):
//   - The first tap starts the loop with the bars that ended when your
//     foot went DOWN, as if they had started repeating right then. So the
//     loop is the past delayed by exactly loopBars bars, in time with what
//     you played however early or late you tap: the tap only places the
//     seam, where the loop's end meets its start.
//   - Every later tap adds the bars you just played on top (a layer), in
//     time with the loop you were playing along to.
//   - A double tap clears the loop: it fades out at once, and the next tap
//     starts a new one.
// Tap just BEFORE the "1" after the bar you want. A new layer is heard
// once your foot is up, so a tap on the 1 itself misses the 1 on its first
// repeat.
//
// Without overdub (the 11-29 way): a tap starts the loop, and the next tap
// stops it at its next bar line, counted from the seam, so it stops where
// it started in the bar.
//
// One switch, three jobs: PedalTaps tells a tap (a press shorter than
// pedalTapTime) from a hold, and a double tap from two taps. The hold is
// the sustain, as before, but it starts pedalTapTime after the press, when
// it can't be a tap any more.

#pragma once

#include <algorithm>
#include <cmath>
#include <vector>
#include "Settings.h"

// Splits the pedal into taps, double taps and holds. Call update() once
// per block with the debounced pedal.
class PedalTaps {
public:
	// latencyFrames: how late the debounced pedal changes, so a tap can
	// be placed where the foot really went down. doubleTaps: whether two
	// quick taps make a double tap (overdub) or stay two taps.
	void setup(float sampleRate, int blockFrames, int latencyFrames,
		bool doubleTaps = config::loopOverdub) {
		framesPerBlock = blockFrames;
		latency = latencyFrames;
		tapFrames = int(config::pedalTapTime * sampleRate);
		doubleTapFrames = int(config::doubleTapTime * sampleRate);
		detectDoubleTaps = doubleTaps;
	}

	void update(bool held) {
		tap = false;
		doubleTap = false;
		if (framesSinceTap < noTapYet) {
			framesSinceTap += framesPerBlock;
		}
		if (held) {
			heldFrames += framesPerBlock;
		} else if (wasHeld) {
			// Released: a short press is a tap.
			if (config::looper && heldFrames < tapFrames) {
				// From the last tap's release to this press.
				int gap = framesSinceTap - heldFrames;
				if (detectDoubleTaps && gap <= doubleTapFrames) {
					doubleTap = true;
					// A third quick tap is a single tap again.
					framesSinceTap = noTapYet;
				} else {
					tap = true;
					framesSinceTap = 0;
				}
				pressFramesAgo = heldFrames + latency;
			}
			heldFrames = 0;
		}
		wasHeld = held;
	}

	// The sustain: the pedal held for longer than a tap.
	bool holding() const {
		if (!config::looper) {
			return wasHeld;
		}
		return wasHeld && heldFrames >= tapFrames;
	}

	// True for the one block in which a single tap ended.
	bool tapped() const {
		return tap;
	}

	// True for the one block in which the second tap of a double ended.
	bool doubleTapped() const {
		return doubleTap;
	}

	// How many frames ago the tapping foot went down.
	int framesSincePress() const {
		return pressFramesAgo;
	}

private:
	static constexpr int noTapYet = 1 << 30;

	int framesPerBlock = 16;
	int latency = 0;
	int tapFrames = 0;
	int doubleTapFrames = 0;
	bool detectDoubleTaps = false;
	int heldFrames = 0;
	int pressFramesAgo = 0;
	int framesSinceTap = noTapYet;
	bool wasHeld = false;
	bool tap = false;
	bool doubleTap = false;
};

class Looper {
public:
	// Allocates the recordings, so call it from setup(), not render().
	void setup(float sampleRate, bool overdub = config::loopOverdub) {
		overdubbing = overdub;
		float barSeconds = 60.0f / config::loopTempo
			* float(config::loopBeatsPerBar);
		barFrames = int(lroundf(barSeconds * sampleRate));
		loopFrames = barFrames * config::loopBars;
		fadeFrames = int(config::loopFade * sampleRate);
		fadeFrames = std::max(1, std::min(fadeFrames, loopFrames / 2));
		loopLeft.assign(loopFrames, 0.0f);
		loopRight.assign(loopFrames, 0.0f);
		// A layer's frames (its run-in and one loop) stay in the history
		// until they are in the loop: at most two loops and the run-in
		// after they were played, plus a second for the tap.
		historyFrames = 2 * (loopFrames + fadeFrames) + int(sampleRate);
		historyLeft.assign(historyFrames, 0.0f);
		historyRight.assign(historyFrames, 0.0f);
		wipedFrames = loopFrames;
	}

	float loopSeconds(float sampleRate) const {
		return float(loopFrames) / sampleRate;
	}

	bool playing() const {
		return active;
	}

	// How many taps went into the loop playing now (0 when it's off).
	int layerCount() const {
		return layers;
	}

	// A tap: loop the bars that ended framesSincePress frames ago. With
	// overdub they join the loop playing (or start one); without, a tap
	// while it plays stops it at its next bar line (a tap before it fades
	// out cancels the stop).
	void tap(int framesSincePress) {
		if (!active) {
			start(framesSincePress);
			return;
		}
		if (clearing) {
			return;
		}
		if (overdubbing) {
			addLayer(framesSincePress);
			return;
		}
		if (stopping) {
			if (framesUntilStop > fadeFrames) {
				stopping = false;
			}
			return;
		}
		int nextBarLine = (position + fadeFrames + barFrames - 1)
			/ barFrames * barFrames;
		framesUntilStop = nextBarLine - position;
		stopping = true;
	}

	// A double tap: the loop fades out now, and the next tap starts a new
	// one.
	void clear() {
		if (!active || clearing) {
			return;
		}
		clearing = true;
		stopping = false;
		framesUntilStop = fadeFrames;
	}

	// One frame: the live sound in (kept for later layers), the loop out.
	void process(float liveLeft, float liveRight, float& outLeft,
		float& outRight) {
		historyLeft[writeIndex] = liveLeft;
		historyRight[writeIndex] = liveRight;
		writeIndex++;
		if (writeIndex >= historyFrames) {
			writeIndex = 0;
		}
		outLeft = 0.0f;
		outRight = 0.0f;
		if (!active) {
			wipeSome();
			return;
		}

		// The loop so far, plus any layer not copied into it yet, read
		// straight from the history. A new layer fades in, so it doesn't
		// click in the middle of the loop.
		float left = loopLeft[position];
		float right = loopRight[position];
		for (int i = 0; i < pendingCount; i++) {
			Layer& layer = pending[i];
			int frame = layerFrameAt(layer, position);
			if (isCopied(layer, frame)) {
				continue;
			}
			float layerLeft = 0.0f;
			float layerRight = 0.0f;
			readLayer(layer, frame, layerLeft, layerRight);
			float share = 1.0f;
			if (layer.framesSinceArrival < fadeFrames) {
				share = (float(layer.framesSinceArrival) + 0.5f)
					/ float(fadeFrames);
			}
			left += share * layerLeft;
			right += share * layerRight;
		}

		// Fade out before the bar line it stops at, or at once to clear.
		float gain = 1.0f;
		if ((stopping || clearing) && framesUntilStop <= fadeFrames) {
			gain = (float(framesUntilStop) - 0.5f) / float(fadeFrames);
		}
		outLeft = gain * left;
		outRight = gain * right;

		copyLayers();
		position++;
		if (position >= loopFrames) {
			position = 0;
		}
		if (stopping || clearing) {
			framesUntilStop--;
			if (framesUntilStop <= 0) {
				stop();
			}
		}
	}

private:
	// A layer still being copied into the loop. Its frame f (0 to
	// loopFrames - 1) is the live sound loopFrames - f frames before the
	// press, and plays at loop position firstPosition + f. Frames before
	// aheadStart had already been passed by the loop when the layer
	// arrived, so they are copied at once; the rest are copied just after
	// they are first played, so the layer's fade-in is heard.
	struct Layer {
		int sourceStart = 0;
		int firstPosition = 0;
		int aheadStart = 0;
		int behindCopied = 0;
		int aheadCopied = 0;
		int framesSinceArrival = 0;
	};

	static constexpr int maxPendingLayers = 8;
	// Frames copied per frame from the part behind the loop's position.
	static constexpr int behindCopyRate = 2;
	// Frames of the old loop zeroed per frame after it stops.
	static constexpr int wipeRate = 256;

	void start(int framesSincePress) {
		finishWipe();
		position = framesSincePress % loopFrames;
		active = true;
		stopping = false;
		clearing = false;
		layers = 0;
		addLayer(framesSincePress);
	}

	void addLayer(int framesSincePress) {
		if (pendingCount == maxPendingLayers) {
			// Rare (many taps within one loop): finish the oldest now.
			copyRest(pending[0]);
			removeLayer(0);
		}
		Layer& layer = pending[pendingCount];
		pendingCount++;
		int pressIndex = wrapHistory(writeIndex - framesSincePress);
		layer.sourceStart = wrapHistory(pressIndex - loopFrames
			- fadeFrames);
		// The loop is this far past the press's place in it.
		int behind = framesSincePress % loopFrames;
		layer.firstPosition = wrapLoop(position - behind);
		layer.aheadStart = behind;
		layer.behindCopied = 0;
		layer.aheadCopied = 0;
		layer.framesSinceArrival = 0;
		layers++;
	}

	// Called once per frame, after the frame at position is played.
	void copyLayers() {
		int i = 0;
		while (i < pendingCount) {
			Layer& layer = pending[i];
			for (int n = 0; n < behindCopyRate
				&& layer.behindCopied < layer.aheadStart; n++) {
				copyFrame(layer, layer.behindCopied);
				layer.behindCopied++;
			}
			int played = layerFrameAt(layer, position);
			if (played == layer.aheadStart + layer.aheadCopied) {
				copyFrame(layer, played);
				layer.aheadCopied++;
			}
			layer.framesSinceArrival++;
			if (layer.behindCopied == layer.aheadStart
				&& layer.aheadStart + layer.aheadCopied == loopFrames) {
				removeLayer(i);
			} else {
				i++;
			}
		}
	}

	void copyRest(Layer& layer) {
		for (int frame = 0; frame < loopFrames; frame++) {
			if (!isCopied(layer, frame)) {
				copyFrame(layer, frame);
			}
		}
	}

	void removeLayer(int index) {
		for (int i = index; i + 1 < pendingCount; i++) {
			pending[i] = pending[i + 1];
		}
		pendingCount--;
	}

	bool isCopied(const Layer& layer, int frame) const {
		if (frame < layer.aheadStart) {
			return frame < layer.behindCopied;
		}
		return frame - layer.aheadStart < layer.aheadCopied;
	}

	int layerFrameAt(const Layer& layer, int loopPosition) const {
		return wrapLoop(loopPosition - layer.firstPosition);
	}

	void copyFrame(const Layer& layer, int frame) {
		float left = 0.0f;
		float right = 0.0f;
		readLayer(layer, frame, left, right);
		int target = wrapLoop(layer.firstPosition + frame);
		loopLeft[target] += left;
		loopRight[target] += right;
	}

	// The layer's frame, from the history. Its end fades into the run-in
	// (the frames just before it), which leads into its start, so the
	// seam doesn't click.
	void readLayer(const Layer& layer, int frame, float& left,
		float& right) const {
		int index = wrapHistory(layer.sourceStart + fadeFrames + frame);
		left = historyLeft[index];
		right = historyRight[index];
		int seamStart = loopFrames - fadeFrames;
		if (frame >= seamStart) {
			int runIn = frame - seamStart;
			float share = (float(runIn) + 0.5f) / float(fadeFrames);
			int runInIndex = wrapHistory(layer.sourceStart + runIn);
			left = (1.0f - share) * left
				+ share * historyLeft[runInIndex];
			right = (1.0f - share) * right
				+ share * historyRight[runInIndex];
		}
	}

	void stop() {
		active = false;
		stopping = false;
		clearing = false;
		pendingCount = 0;
		layers = 0;
		// Zero the old loop a little at a time, not all in one block.
		wipedFrames = 0;
	}

	void wipeSome() {
		if (wipedFrames >= loopFrames) {
			return;
		}
		int count = std::min(wipeRate, loopFrames - wipedFrames);
		std::fill(loopLeft.begin() + wipedFrames,
			loopLeft.begin() + wipedFrames + count, 0.0f);
		std::fill(loopRight.begin() + wipedFrames,
			loopRight.begin() + wipedFrames + count, 0.0f);
		wipedFrames += count;
	}

	void finishWipe() {
		std::fill(loopLeft.begin() + wipedFrames, loopLeft.end(), 0.0f);
		std::fill(loopRight.begin() + wipedFrames, loopRight.end(),
			0.0f);
		wipedFrames = loopFrames;
	}

	int wrapHistory(int index) const {
		index %= historyFrames;
		if (index < 0) {
			index += historyFrames;
		}
		return index;
	}

	int wrapLoop(int index) const {
		index %= loopFrames;
		if (index < 0) {
			index += loopFrames;
		}
		return index;
	}

	bool overdubbing = true;
	int barFrames = 1;
	int loopFrames = 1;
	int fadeFrames = 1;
	int historyFrames = 1;
	std::vector<float> historyLeft;
	std::vector<float> historyRight;
	std::vector<float> loopLeft;
	std::vector<float> loopRight;
	int writeIndex = 0;
	Layer pending[maxPendingLayers];
	int pendingCount = 0;
	int layers = 0;
	int wipedFrames = 0;
	// Where the loop is, 0 to loopFrames - 1, from the seam (the first
	// tap's press).
	int position = 0;
	int framesUntilStop = 0;
	bool active = false;
	bool stopping = false;
	bool clearing = false;
};
