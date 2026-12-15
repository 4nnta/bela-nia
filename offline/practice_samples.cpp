// practice_samples.cpp
// Renders a practice sample pack, to play the instrument's sounds from a
// MIDI keyboard while the basket is still being built. Every sample is
// real rice from a recorded take, run through the instrument's own audio
// code (take_replay.cpp, which copies render.cpp's path). Only the
// gestures are scripted: what the motion sensor and the pedal would have
// reported.
//
// Build:
//   clang++ -std=c++17 -O2 -I../basket \
//       practice_samples.cpp -o practice_samples
// Run:
//   ./practice_samples take-01-input.wav take-04-input.wav output-folder
//       [dry-options]
// With dry-options it renders only the rain and hold notes with the dry
// rice turned down (half, quarter, none), to choose a balance by ear.
//
// Writes 32-bit float WAVs, raw from the instrument (no fades, no gain);
// a later step trims, fades and sets one gain for the whole pack.

#define TAKE_REPLAY_NO_MAIN
#include "take_replay.cpp"

// Take 01 was recorded with the codec's input gain at 10 dB and
// inputGain 1.0. Settings.h now has the codec at 0 dB and inputGain 3.16,
// so take 01 is scaled down by the same 10 dB before it is played.
const float take01Scale = 1.0f / 3.16f;

// The 12-tone equal-tempered neighbours of the ngũ cung notes, in cents
// above Hò (C, D, F, G, A), to compare with the traditional tuning.
const float temperedCents[config::noteCount] = {
	0.0f, 200.0f, 500.0f, 700.0f, 900.0f
};

const char* const noteNames[config::noteCount] = {
	"ho", "xu", "xang", "xe", "cong"
};

// ---------------------------------------------------------------------------
// Scripted gestures
// ---------------------------------------------------------------------------

// What the sensor and pedal report through a render. Times are seconds
// on the render's own clock (from the start of its audio).
struct Script {
	bool dryOnly = false;
	float swirl = 0.0f;
	// The shake is 1 inside these (start, end) bursts and 0 elsewhere.
	std::vector<std::pair<double, double>> shakeBursts;
	// -1 is a shake toward you (bright), +1 away from you (dark).
	float distance = 0.0f;
	int leadNote = 0;
	// The pedal goes down at this time and stays down; below 0 = never.
	double pedalFrom = -1.0;
	// The basket is thrown at these times.
	std::vector<double> throws;
};

// The sensor values a script gives at one moment.
static MotionValues scriptValues(const Script& script, double seconds,
	float rate) {
	MotionValues values;
	values.sensorFound = true;
	values.swirl = script.swirl;
	values.shake = 0.0f;
	for (const auto& burst : script.shakeBursts) {
		if (seconds >= burst.first && seconds < burst.second) {
			values.shake = 1.0f;
		}
	}
	// A pure front-back shake: near/far is heard, the pan stays centred.
	values.leftRight = 0.0f;
	values.frontBack = 1.0f;
	values.pan = 0.0f;
	values.distance = script.distance;
	values.leadNote = script.leadNote;
	values.still = false;
	values.pedalHeld = script.pedalFrom >= 0.0
		&& seconds >= script.pedalFrom;
	for (double throwTime : script.throws) {
		if (throwTime <= seconds) {
			values.throwCount++;
			values.throwFrame = (unsigned long long)llround(throwTime * rate);
		}
	}
	return values;
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

struct Render {
	std::vector<float> left;
	std::vector<float> right;
	std::vector<double> catchSeconds;
};

// A stretch of a take, from startSeconds to endSeconds, scaled.
static Audio excerpt(const Audio& take, double startSeconds,
	double endSeconds, float scale) {
	Audio piece;
	piece.sampleRate = take.sampleRate;
	size_t first = size_t(startSeconds * take.sampleRate);
	size_t last = std::min(size_t(endSeconds * take.sampleRate),
		take.left.size());
	for (size_t frame = first; frame < last; frame++) {
		piece.left.push_back(scale * take.left[frame]);
		piece.right.push_back(scale * take.right[frame]);
	}
	return piece;
}

// Plays audio through a fresh instrument, gestures from the script.
static Render play(const Audio& input, const Script& script) {
	float rate = input.sampleRate;
	Instrument instrument;
	instrument.setup(rate);
	size_t frames = input.left.size();
	Render result;
	result.left.assign(frames, 0.0f);
	result.right.assign(frames, 0.0f);
	for (size_t blockStart = 0; blockStart < frames;
		blockStart += framesPerBlock) {
		double seconds = double(blockStart) / rate;
		instrument.startBlock(scriptValues(script, seconds, rate));
		size_t blockEnd = std::min(blockStart + framesPerBlock, frames);
		for (size_t frame = blockStart; frame < blockEnd; frame++) {
			instrument.processFrame(input.left[frame], input.right[frame],
				frame, script.dryOnly, result.left[frame],
				result.right[frame]);
		}
	}
	for (unsigned long long frame : instrument.catchFrames) {
		result.catchSeconds.push_back(double(frame) / rate);
	}
	return result;
}

// Writes part of a render as a 32-bit float WAV.
static bool writeFloatWav(const std::string& path, const Render& render,
	double fromSeconds, double toSeconds, float rate) {
	size_t first = size_t(fromSeconds * rate);
	size_t last = std::min(size_t(toSeconds * rate), render.left.size());
	FILE* file = fopen(path.c_str(), "wb");
	if (!file || last <= first) {
		printf("Could not write %s\n", path.c_str());
		return false;
	}
	uint32_t dataBytes = uint32_t((last - first) * 8);
	fwrite("RIFF", 1, 4, file);
	writeBytes(file, 36 + dataBytes, 4);
	fwrite("WAVEfmt ", 1, 8, file);
	writeBytes(file, 16, 4);
	// Format 3 = IEEE float, 2 channels, 32 bits.
	writeBytes(file, 3, 2);
	writeBytes(file, 2, 2);
	writeBytes(file, uint32_t(rate), 4);
	writeBytes(file, uint32_t(rate) * 8, 4);
	writeBytes(file, 8, 2);
	writeBytes(file, 32, 2);
	fwrite("data", 1, 4, file);
	writeBytes(file, dataBytes, 4);
	for (size_t frame = first; frame < last; frame++) {
		float pair[2] = {render.left[frame], render.right[frame]};
		fwrite(pair, sizeof(float), 2, file);
	}
	fclose(file);
	printf("Wrote %s (%.2f s)\n", path.c_str(),
		double(last - first) / rate);
	return true;
}

// ---------------------------------------------------------------------------
// The pack
// ---------------------------------------------------------------------------

// Rain and hold come from take 04's steadiest swirl: 4 s to settle in,
// then 12 s kept.
const double swirlStart = 17.0;
const double swirlKeepFrom = 21.0;
const double swirlEnd = 33.0;
// The pedal goes down here, so the grain cloud has 1.5 s of swirl behind
// it and is fully in by the time the sample starts.
const double pedalDown = 19.5;

// The notes have no dry rice (Phong's pick from the dry-balance
// comparison, 11-29): the instrument's dry duck (Settings.h dryDuck)
// takes it out at this swirl and with the pedal down. The dry rice has
// its own pad.

// Rain (swirling) and hold (swirling, pedal down) on each note.
static bool renderNotes(const Audio& take04, const std::string& folder,
	const std::string& tuning) {
	Audio swirl = excerpt(take04, swirlStart, swirlEnd, 1.0f);
	double keepFrom = swirlKeepFrom - swirlStart;
	double keepTo = swirlEnd - swirlStart;
	for (int note = 0; note < config::noteCount; note++) {
		Script rain;
		rain.swirl = forcedSwirl;
		rain.leadNote = note;
		Script hold = rain;
		hold.pedalFrom = pedalDown - swirlStart;
		std::string number = std::to_string(note + 1);
		std::string name = std::string(noteNames[note]);
		std::string rainPath = folder + "/" + tuning + "-rain-" + number
			+ "-" + name + ".wav";
		std::string holdPath = folder + "/" + tuning + "-hold-" + number
			+ "-" + name + ".wav";
		if (!writeFloatWav(rainPath, play(swirl, rain), keepFrom, keepTo,
				swirl.sampleRate)) {
			return false;
		}
		if (!writeFloatWav(holdPath, play(swirl, hold), keepFrom, keepTo,
				swirl.sampleRate)) {
			return false;
		}
	}
	return true;
}

// One piezo hit, played twice with a throw before each: the first catch
// is a kick and the second a snare (drumChoice Alternate). The air time
// sets the toss height, and so the hit's size.
struct Hit {
	const char* name;
	const Audio* take;
	double seconds;
	float scale;
};

const double hitLeadIn = 1.0;
const double hitLeadOut = 1.4;
const double drumLength = 1.2;
// Start each drum sample just before the catch is heard.
const double drumPreRoll = 0.010;

static bool renderHit(const Hit& hit, const char* sizeName, double airTime,
	const std::string& folder) {
	Audio once = excerpt(*hit.take, hit.seconds - hitLeadIn,
		hit.seconds + hitLeadOut, hit.scale);
	Audio twice = once;
	twice.left.insert(twice.left.end(), once.left.begin(), once.left.end());
	twice.right.insert(twice.right.end(), once.right.begin(),
		once.right.end());
	double copyLength = hitLeadIn + hitLeadOut;
	Script script;
	script.throws = {hitLeadIn - airTime, copyLength + hitLeadIn - airTime};
	Render render = play(twice, script);
	if (render.catchSeconds.size() != 2) {
		printf("Hit %s %s: expected 2 catches, heard %zu\n", hit.name,
			sizeName, render.catchSeconds.size());
		return false;
	}
	const char* drums[2] = {"kick", "snare"};
	double hitTimes[2] = {hitLeadIn, copyLength + hitLeadIn};
	for (int copy = 0; copy < 2; copy++) {
		double heard = render.catchSeconds[copy];
		printf("  %s %s %s: catch heard %+.1f ms from the hit\n", drums[copy],
			hit.name, sizeName, 1000.0 * (heard - hitTimes[copy]));
		std::string path = folder + "/" + drums[copy] + "-" + hit.name + "-"
			+ sizeName + ".wav";
		if (!writeFloatWav(path, render, heard - drumPreRoll,
				heard - drumPreRoll + drumLength, twice.sampleRate)) {
			return false;
		}
	}
	return true;
}

// A shake stroke: the shaker opens around one rice slam in take 04.
const double strokeLead = 2.0;
const double strokeOpenBefore = 0.03;
const double strokeOpenAfter = 0.10;
const double strokeKeep = 0.40;

static bool renderStroke(const Audio& take04, double slamSeconds,
	float distance, const std::string& path) {
	Audio piece = excerpt(take04, slamSeconds - strokeLead,
		slamSeconds + strokeKeep + 0.1, 1.0f);
	Script script;
	script.shakeBursts = {{strokeLead - strokeOpenBefore,
		strokeLead + strokeOpenAfter}};
	script.distance = distance;
	return writeFloatWav(path, play(piece, script),
		strokeLead - strokeOpenBefore, strokeLead + strokeKeep,
		piece.sampleRate);
}

// The dry rice's level against Settings.h's dryLevel, with each option's
// file-name prefix: half (-6 dB), a quarter (-12 dB) and none.
struct DryOption {
	const char* prefix;
	float scale;
};
const DryOption dryOptions[] = {
	{"dry-half", 0.5f},
	{"dry-quarter", 0.25f},
	{"dry-none", 0.0f},
};

int main(int argumentCount, char** arguments) {
	bool dryOptionsOnly = argumentCount == 5
		&& std::string(arguments[4]) == "dry-options";
	if (argumentCount != 4 && !dryOptionsOnly) {
		printf("Usage: practice_samples take-01-input.wav "
			"take-04-input.wav output-folder [dry-options]\n");
		return 1;
	}
	Audio take01;
	Audio take04;
	if (!readWav(arguments[1], take01) || !readWav(arguments[2], take04)) {
		printf("Could not read the takes\n");
		return 1;
	}
	std::string folder = arguments[3];

	if (dryOptionsOnly) {
		for (const DryOption& option : dryOptions) {
			replayDryScale = option.scale;
			if (!renderNotes(take04, folder, option.prefix)) {
				return 1;
			}
		}
		replayDryScale = 1.0f;
		return 0;
	}

	// Rain and hold, in the traditional tuning and the tempered one.
	if (!renderNotes(take04, folder, "traditional")) {
		return 1;
	}
	replayNoteCents = temperedCents;
	if (!renderNotes(take04, folder, "tempered")) {
		return 1;
	}
	replayNoteCents = config::noteCents;

	// Dry rice alone, the same 12 s.
	Audio swirl = excerpt(take04, swirlStart, swirlEnd, 1.0f);
	Script dry;
	dry.dryOnly = true;
	if (!writeFloatWav(folder + "/dry-rice-swirl.wav", play(swirl, dry),
			swirlKeepFrom - swirlStart, swirlEnd - swirlStart,
			swirl.sampleRate)) {
		return 1;
	}

	// Beat. A = take 01's real toss (catch at 75.60 s); B = take 04's
	// hardest hit; C = a hard rice slam in take 04.
	const Hit hitA = {"A", &take01, 75.60, take01Scale};
	const Hit hitB = {"B", &take04, 14.98, 1.0f};
	const Hit hitC = {"C", &take04, 24.90, 1.0f};
	// Air times 0.20 / 0.32 / 0.45 s = tosses of 5, 13 and 25 cm.
	bool beatOk = renderHit(hitA, "soft", 0.20, folder)
		&& renderHit(hitA, "medium", 0.32, folder)
		&& renderHit(hitA, "hard", 0.45, folder)
		&& renderHit(hitB, "medium", 0.32, folder)
		&& renderHit(hitC, "medium", 0.32, folder);
	if (!beatOk) {
		return 1;
	}

	// Shaker strokes on three rice slams, near (bright) and far (dark).
	const double slams[3] = {23.69, 24.27, 25.48};
	for (int stroke = 0; stroke < 3; stroke++) {
		std::string number = std::to_string(stroke + 1);
		if (!renderStroke(take04, slams[stroke], -1.0f,
				folder + "/shaker-near-" + number + ".wav")
			|| !renderStroke(take04, slams[stroke], 1.0f,
				folder + "/shaker-far-" + number + ".wav")) {
			return 1;
		}
	}
	return 0;
}
