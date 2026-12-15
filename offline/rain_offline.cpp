// Offline rain test: runs a piezo recording through the instrument's own
// resonator code (Resonator.h, DspTools.h and Settings.h from the Bela
// project), so the ngũ cung rain can be heard without the Bela.
//
// Build:
//   clang++ -std=c++17 -O2 -I../basket \
//       rain_offline.cpp -o rain_offline
// Run:
//   ./rain_offline piezo-take.wav output-folder
//
// It reads the left channel (piezo A, on the base) and writes four files:
//   1-rain-only.wav          the resonators alone, lead note Hò
//   2-rain-held.wav          the same with the pedal's 5 s ring
//   3-rain-note-walk.wav     the lead note steps through all five notes,
//                            4 s each, as if you tilted the basket
//   4-bela-now-no-sensor.wav what the Bela plays now with no motion
//                            sensor: dry rice, rain at 0.6 and hiss

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "Settings.h"
#include "DspTools.h"
#include "Resonator.h"
#include "wav_io.h"

// Bela's audio block size, so the per-block updates match the board.
const int framesPerBlock = 16;

// How long each lead note lasts in the note walk, in seconds.
const float secondsPerNote = 4.0f;

struct RenderPlan {
	const char* fileName;
	// The swirl amount: how hard the rice drives the resonators (0 to 1).
	float swirl;
	float ringTime;
	bool walkNotes;
	// true = the whole no-sensor instrument (dry, rain, hiss) in stereo;
	// false = the resonators alone, the same in both ears.
	bool wholeInstrument;
};

static void render(const Audio& input, const RenderPlan& plan,
	const std::string& folder) {
	float rate = input.sampleRate;
	float blocksPerSecond = rate / framesPerBlock;

	HighPass inputFilter;
	inputFilter.setup(config::inputHighPass, rate);

	// The ngũ cung notes at Hò's octave, as in the Bela's setup().
	float notes[config::noteCount];
	for (int note = 0; note < config::noteCount; note++) {
		float ratio = powf(2.0f, config::noteCents[note] / 1200.0f);
		notes[note] = config::hoFrequency * ratio;
	}
	ResonatorBank bank;
	bank.setup(notes, config::noteCount, plan.ringTime, rate,
		blocksPerSecond);

	LowPass hissFilter;
	float brightRatio = config::hissBrightCutoff / config::hissDullCutoff;
	hissFilter.setup(config::hissDullCutoff * powf(brightRatio, plan.swirl),
		rate);

	size_t frames = input.left.size();
	std::vector<float> left(frames, 0.0f);
	std::vector<float> right(frames, 0.0f);
	int framesPerNote = int(secondsPerNote * rate);

	for (size_t blockStart = 0; blockStart < frames;
		blockStart += framesPerBlock) {
		int leadNote = 0;
		if (plan.walkNotes) {
			leadNote = int(blockStart / framesPerNote) % config::noteCount;
		}
		bank.setRingTime(plan.ringTime);
		bank.setLeadNote(leadNote, config::otherNotesLevel);

		size_t blockEnd = blockStart + framesPerBlock;
		if (blockEnd > frames) {
			blockEnd = frames;
		}
		for (size_t frame = blockStart; frame < blockEnd; frame++) {
			float base = inputFilter.process(config::inputGain
				* input.left[frame]);
			float ring = config::rainLevel
				* bank.process(plan.swirl * base);
			float outLeft = ring;
			float outRight = ring;
			if (plan.wholeInstrument) {
				// One piezo only, so the wall input is silent: the right
				// side gets the dry crossfeed and the hiss, no wall ring.
				float hiss = plan.swirl * config::hissLevel
					* hissFilter.process(base);
				outLeft = config::dryLevel * base + ring + hiss;
				outRight = config::dryLevel * config::dryCrossfeed * base
					+ hiss;
			}
			left[frame] = tanhf(config::masterLevel * outLeft);
			right[frame] = tanhf(config::masterLevel * outRight);
		}
	}

	std::string path = folder + "/" + plan.fileName;
	if (writeWav(path, left, right, rate)) {
		printf("wrote %s\n", path.c_str());
	} else {
		printf("could not write %s\n", path.c_str());
	}
}

int main(int argumentCount, char** arguments) {
	if (argumentCount < 3) {
		printf("usage: rain_offline piezo-take.wav output-folder\n");
		return 1;
	}
	Audio input;
	if (!readWav(arguments[1], input)) {
		printf("could not read %s (16-bit or float WAV only)\n",
			arguments[1]);
		return 1;
	}
	printf("read %.1f s at %.0f Hz\n",
		input.left.size() / input.sampleRate, input.sampleRate);

	const RenderPlan plans[] = {
		{"1-rain-only.wav", 1.0f, config::ringTime, false, false},
		{"2-rain-held.wav", 1.0f, config::heldRingTime, false, false},
		{"3-rain-note-walk.wav", 1.0f, config::ringTime, true, false},
		{"4-bela-now-no-sensor.wav", config::noSensorRain,
			config::ringTime, false, true},
	};
	for (const RenderPlan& plan : plans) {
		render(input, plan, arguments[2]);
	}
	return 0;
}
