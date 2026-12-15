// Rain variants: ways to make the rice itself sound pitched, instead of a
// pitched pad on top of it. Every file is wet only (no dry rice) and the
// same in both ears, with Hò as the lead note.
//
// Build:
//   clang++ -std=c++17 -O2 -I../basket \
//       rain_variants.cpp -o rain_variants
// Run:
//   ./rain_variants piezo-take.wav output-folder
//
//   5-short-ring-0.15s.wav       the instrument's resonators, rings cut
//                                from 0.8 s to 0.15 s
//   6-very-short-ring-0.05s.wav  0.05 s: each grain is a tiny pitched tick
//   7-scatter.wav                one note hears the rice at a time, the
//                                note changing at random every 40 ms
//   8-comb-gritty.wav            comb filters instead of resonators: the
//                                note plus its harmonics, so the grit stays
//   9-scatter-one-note-walk.wav  7's sound, but one note at a time for 8 s
//                                each: Hò, Xự, Xang, Xê, Cống
//   10-comb-one-note-walk.wav    8's sound, the same one-note walk
//   11-reference-tones.wav       the five notes as plain tones, 2 s each,
//                                to compare the walks against

#include <cmath>
#include <random>
#include <string>
#include <vector>
#include "Settings.h"
#include "DspTools.h"
#include "Resonator.h"
#include "wav_io.h"

// Bela's audio block size, so the per-block updates match the board.
const int framesPerBlock = 16;

// Scatter: how often the rice moves to a new note, in seconds.
const float scatterSeconds = 0.04f;

// Scatter: the chance that the next note is the lead note.
const float scatterLeadChance = 0.4f;

// Comb: the brightness of the ringing harmonics, in Hz.
const float combDampingCutoff = 5000.0f;

// One-note walks: how long each note lasts, and where in the take to start
// (after the quiet opening), in seconds.
const float walkSecondsPerNote = 8.0f;
const float walkStartSeconds = 3.0f;

// Reference tones: length and level of each plain tone.
const float referenceSecondsPerNote = 2.0f;
const float referenceLevel = 0.25f;

// A feedback comb: the input plus itself delayed by one period of the
// note, fed back. Unlike the two-pole resonator, it rings on the note AND
// its harmonics, so the rice keeps its grit while taking on the pitch.
class Comb {
public:
	void setup(float frequency, float ringTime, float sampleRate) {
		damping.setup(combDampingCutoff, sampleRate);
		// The damping filter delays the loop slightly; shorten the delay
		// by the same amount so the note stays in tune.
		float omega = twoPi * frequency / sampleRate;
		float pole = expf(-twoPi * combDampingCutoff / sampleRate);
		float filterDelay = atan2f(pole * sinf(omega),
			1.0f - pole * cosf(omega)) / omega;
		delaySamples = sampleRate / frequency - filterDelay;
		// The ring falls by 60 dB in ringTime.
		feedback = powf(0.001f, 1.0f / (ringTime * frequency));
		// Keeps steady noise at about the same level, like the rain.
		outputGain = sqrtf(1.0f - feedback * feedback);
		buffer.assign(bufferSize, 0.0f);
		writeIndex = 0;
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
		float output = input + feedback * damping.process(delayed);
		buffer[writeIndex] = output;
		writeIndex = (writeIndex + 1) % bufferSize;
		return outputGain * output;
	}

private:
	static constexpr int bufferSize = 4096;
	std::vector<float> buffer;
	LowPass damping;
	float delaySamples = 100.0f;
	float feedback = 0.0f;
	float outputGain = 1.0f;
	int writeIndex = 0;
};

enum class Kind {
	// The instrument's ResonatorBank: all five notes hear all the rice.
	Bank,
	// Five resonators, but only one hears the rice at a time.
	Scatter,
	// Five combs, lead note at full level and the rest at otherNotesLevel.
	Combs
};

struct VariantPlan {
	const char* fileName;
	Kind kind;
	float ringTime;
	// true = one note hears the rice at a time, walkSecondsPerNote each.
	bool walk;
};

static void render(const Audio& input, const VariantPlan& plan,
	const std::string& folder) {
	float rate = input.sampleRate;
	float blocksPerSecond = rate / framesPerBlock;
	const int noteCount = config::noteCount;
	const int leadNote = 0;

	HighPass inputFilter;
	inputFilter.setup(config::inputHighPass, rate);

	float notes[config::noteCount];
	for (int note = 0; note < noteCount; note++) {
		float ratio = powf(2.0f, config::noteCents[note] / 1200.0f);
		notes[note] = config::hoFrequency * ratio;
	}

	ResonatorBank bank;
	bank.setup(notes, noteCount, plan.ringTime, rate, blocksPerSecond);
	Resonator singles[config::noteCount];
	Comb combs[config::noteCount];
	for (int note = 0; note < noteCount; note++) {
		singles[note].setup(notes[note], plan.ringTime, rate,
			ResonatorGain::Noise);
		combs[note].setup(notes[note], plan.ringTime, rate);
	}

	// A fixed seed, so every run scatters the same way.
	std::mt19937 random(742);
	std::uniform_real_distribution<float> chance(0.0f, 1.0f);
	std::uniform_int_distribution<int> otherNote(1, noteCount - 1);
	int framesPerScatter = int(scatterSeconds * rate);
	int scatterNote = leadNote;
	// Each note hears the rice a fifth of the time; this keeps the level.
	// In a walk the one note hears it all the time, so no boost is needed.
	float scatterGain = sqrtf(float(noteCount));
	if (plan.walk) {
		scatterGain = 1.0f;
	}

	// A walk skips the quiet opening and lasts one step per note.
	size_t firstFrame = 0;
	size_t frames = input.left.size();
	int framesPerWalkNote = int(walkSecondsPerNote * rate);
	if (plan.walk) {
		firstFrame = size_t(walkStartSeconds * rate);
		frames = size_t(noteCount) * size_t(framesPerWalkNote);
		if (firstFrame + frames > input.left.size()) {
			frames = input.left.size() - firstFrame;
		}
	}

	std::vector<float> output(frames, 0.0f);
	for (size_t frame = 0; frame < frames; frame++) {
		if (frame % framesPerBlock == 0) {
			bank.setLeadNote(leadNote, config::otherNotesLevel);
		}
		if (frame % framesPerScatter == 0) {
			scatterNote = leadNote;
			if (chance(random) > scatterLeadChance) {
				scatterNote = otherNote(random);
			}
		}
		// The note that hears the rice; -1 means all five hear it.
		int hearingNote = -1;
		if (plan.walk) {
			hearingNote = int(frame / framesPerWalkNote) % noteCount;
		} else if (plan.kind == Kind::Scatter) {
			hearingNote = scatterNote;
		}

		float base = inputFilter.process(config::inputGain
			* input.left[firstFrame + frame]);
		float ring = 0.0f;
		if (plan.kind == Kind::Bank) {
			ring = bank.process(base);
		} else if (plan.kind == Kind::Scatter) {
			for (int note = 0; note < noteCount; note++) {
				float heard = 0.0f;
				if (note == hearingNote) {
					heard = scatterGain * base;
				}
				ring += singles[note].process(heard);
			}
		} else {
			for (int note = 0; note < noteCount; note++) {
				float level = config::otherNotesLevel;
				if (note == leadNote || hearingNote >= 0) {
					level = 1.0f;
				}
				float heard = base;
				if (hearingNote >= 0 && note != hearingNote) {
					heard = 0.0f;
				}
				ring += level * combs[note].process(heard);
			}
		}
		output[frame] = tanhf(config::masterLevel * config::rainLevel
			* ring);
	}

	std::string path = folder + "/" + plan.fileName;
	if (writeWav(path, output, output, rate)) {
		printf("wrote %s\n", path.c_str());
	} else {
		printf("could not write %s\n", path.c_str());
	}
}

// The five notes as plain sine tones, with short fades so they don't click.
static void renderReferenceTones(float rate, const std::string& folder) {
	int framesPerNote = int(referenceSecondsPerNote * rate);
	int fadeFrames = int(0.02f * rate);
	std::vector<float> output(size_t(config::noteCount) * framesPerNote);
	for (int note = 0; note < config::noteCount; note++) {
		float ratio = powf(2.0f, config::noteCents[note] / 1200.0f);
		float frequency = config::hoFrequency * ratio;
		for (int frame = 0; frame < framesPerNote; frame++) {
			float fade = 1.0f;
			if (frame < fadeFrames) {
				fade = float(frame) / fadeFrames;
			} else if (frame > framesPerNote - fadeFrames) {
				fade = float(framesPerNote - frame) / fadeFrames;
			}
			float phase = twoPi * frequency * frame / rate;
			output[size_t(note) * framesPerNote + frame] =
				referenceLevel * fade * sinf(phase);
		}
	}
	std::string path = folder + "/11-reference-tones.wav";
	if (writeWav(path, output, output, rate)) {
		printf("wrote %s\n", path.c_str());
	}
}

int main(int argumentCount, char** arguments) {
	if (argumentCount < 3) {
		printf("usage: rain_variants piezo-take.wav output-folder\n");
		return 1;
	}
	Audio input;
	if (!readWav(arguments[1], input)) {
		printf("could not read %s (16-bit or float WAV only)\n",
			arguments[1]);
		return 1;
	}
	const VariantPlan plans[] = {
		{"5-short-ring-0.15s.wav", Kind::Bank, 0.15f, false},
		{"6-very-short-ring-0.05s.wav", Kind::Bank, 0.05f, false},
		{"7-scatter.wav", Kind::Scatter, 0.15f, false},
		{"8-comb-gritty.wav", Kind::Combs, 0.3f, false},
		{"9-scatter-one-note-walk.wav", Kind::Scatter, 0.15f, true},
		{"10-comb-one-note-walk.wav", Kind::Combs, 0.3f, true},
	};
	for (const VariantPlan& plan : plans) {
		render(input, plan, arguments[2]);
	}
	renderReferenceTones(input.sampleRate, arguments[2]);
	return 0;
}
