// looper_demo.cpp
// A scripted performance that shows the pedal's loop (Looper.h), from
// real rice in recorded takes run through the instrument's own audio code
// (take_replay.cpp). Only the gestures are scripted.
//
// At Settings.h's loop tempo (120 bpm: a bar is 2 s), from 1 s in:
//   bar 1     toss-kick on 1, toss-snare on 3, shakes on 3& and 4&
//   bar 2     tap the pedal just before the 1 (0.15 s early): bar 1
//             loops; start swirling (rain)
//   bars 2-5  the rain walks Hò, Xang, Xê, Cống, one note a bar, over
//             the loop; in bar 4 the pedal is held (the cloud) for 1.5 s
//   bar 5     tap on beat 3: the loop stops at the end of bar 5
//   bar 6     the rain alone
//
// Build:
//   clang++ -std=c++17 -O2 -I../basket \
//       looper_demo.cpp -o looper_demo
// Run:
//   ./looper_demo take-01-input.wav take-04-input.wav output-folder
// Writes looper-demo.wav (the performance) and looper-demo-bed.wav (the
// same, with no swirl after the tap: the loop alone), raw 32-bit float.
// It checks the bed: bars 3 and 4 must repeat bar 1.

#define TAKE_REPLAY_NO_MAIN
#include "take_replay.cpp"

// Take 01 was recorded 10 dB hotter (codec gain), so it is scaled down.
const float take01Scale = 1.0f / 3.16f;

const double firstBar = 1.0;
const double barSeconds = 60.0 / config::loopTempo
	* config::loopBeatsPerBar;
const double beatSeconds = barSeconds / config::loopBeatsPerBar;
const double airTime = 0.32;
const double tapLength = 0.12;
// The loop is the past delayed by exactly a bar, so it is in time however
// early the tap is; the tap only places the seam. Tapped a little before
// the 1, the foot is up before the 1, so the first repeat keeps its kick.
const double tapEarly = 0.15;

// The Bela sees the pedal late by its debounce (as the sensor log does),
// so the scripted foot is heard that much later.
double pedalLatency(float rate) {
	float blocksPerSecond = rate / float(framesPerBlock);
	int blocks = int(config::pedalDebounceTime * blocksPerSecond) + 1;
	return double(blocks * framesPerBlock) / rate;
}
const double renderSeconds = firstBar + 6.0 * barSeconds + 1.5;

// Where the sounds come from: take 01's one real toss-catch, two rice
// slams in take 04 (shaker strokes), and take 04's steadiest swirl.
const double catchInTake01 = 75.60;
const double slamsInTake04[2] = {23.69, 24.27};
const double swirlInTake04 = 17.0;

double barStart(int bar) {
	return firstBar + (bar - 1) * barSeconds;
}

// Adds a stretch of a take into the input, starting at atSeconds, and
// fading out over its last fadeSeconds.
static void place(Audio& input, const Audio& take, double fromSeconds,
	double toSeconds, double atSeconds, float scale,
	double fadeSeconds = 0.0) {
	float rate = take.sampleRate;
	size_t first = size_t(fromSeconds * rate);
	size_t last = std::min(size_t(toSeconds * rate), take.left.size());
	size_t at = size_t(atSeconds * rate);
	size_t fadeFrames = size_t(fadeSeconds * rate);
	for (size_t frame = first; frame < last; frame++) {
		size_t out = at + (frame - first);
		if (out >= input.left.size()) {
			break;
		}
		float gain = scale;
		size_t left = last - frame;
		if (left < fadeFrames) {
			gain *= float(left) / float(fadeFrames);
		}
		input.left[out] += gain * take.left[frame];
		input.right[out] += gain * take.right[frame];
	}
}

struct Gestures {
	std::vector<double> throws;
	std::vector<std::pair<double, double>> shakes;
	std::vector<std::pair<double, double>> pedalDowns;
	double swirlFrom = 0.0;
	double swirlTo = 0.0;
};

static MotionValues gesturesAt(const Gestures& gestures, double seconds,
	float rate) {
	MotionValues values;
	values.sensorFound = true;
	values.frontBack = 1.0f;
	values.distance = -1.0f;
	for (const auto& shake : gestures.shakes) {
		if (seconds >= shake.first && seconds < shake.second) {
			values.shake = 1.0f;
		}
	}
	double pedalSeen = seconds - pedalLatency(rate);
	for (const auto& down : gestures.pedalDowns) {
		if (pedalSeen >= down.first && pedalSeen < down.second) {
			values.pedalHeld = true;
		}
	}
	if (seconds >= gestures.swirlFrom && seconds < gestures.swirlTo) {
		values.swirl = forcedSwirl;
	}
	// One note a bar from bar 2: Hò, Xang, Xê, Cống, then Xự.
	const int notes[5] = {0, 2, 3, 4, 1};
	int bar = int((seconds - firstBar) / barSeconds) + 1;
	if (bar >= 2) {
		values.leadNote = notes[std::min(bar - 2, 4)];
	}
	for (double throwTime : gestures.throws) {
		if (throwTime <= seconds) {
			values.throwCount++;
			values.throwFrame = (unsigned long long)llround(throwTime * rate);
		}
	}
	return values;
}

struct Result {
	std::vector<float> left;
	std::vector<float> right;
	std::vector<double> catches;
	std::vector<std::pair<double, double>> loopOn;
};

static Result perform(const Audio& input, const Gestures& gestures) {
	float rate = input.sampleRate;
	Instrument instrument;
	instrument.setup(rate);
	size_t frames = input.left.size();
	Result result;
	result.left.assign(frames, 0.0f);
	result.right.assign(frames, 0.0f);
	bool wasPlaying = false;
	for (size_t blockStart = 0; blockStart < frames;
		blockStart += framesPerBlock) {
		double seconds = double(blockStart) / rate;
		instrument.startBlock(gesturesAt(gestures, seconds, rate));
		if (instrument.loopPlaying() && !wasPlaying) {
			result.loopOn.push_back({seconds, -1.0});
		}
		if (!instrument.loopPlaying() && wasPlaying) {
			result.loopOn.back().second = seconds;
		}
		wasPlaying = instrument.loopPlaying();
		size_t blockEnd = std::min(blockStart + framesPerBlock, frames);
		for (size_t frame = blockStart; frame < blockEnd; frame++) {
			instrument.processFrame(input.left[frame], input.right[frame],
				frame, false, result.left[frame], result.right[frame]);
		}
	}
	for (unsigned long long frame : instrument.catchFrames) {
		result.catches.push_back(double(frame) / rate);
	}
	return result;
}

static bool writeFloat(const std::string& path, const Result& result,
	float rate) {
	FILE* file = fopen(path.c_str(), "wb");
	if (!file) {
		printf("Could not write %s\n", path.c_str());
		return false;
	}
	uint32_t dataBytes = uint32_t(result.left.size() * 8);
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
	for (size_t frame = 0; frame < result.left.size(); frame++) {
		float pair[2] = {result.left[frame], result.right[frame]};
		fwrite(pair, sizeof(float), 2, file);
	}
	fclose(file);
	printf("Wrote %s\n", path.c_str());
	return true;
}

static void report(const char* name, const Result& result) {
	printf("%s:", name);
	for (double seconds : result.catches) {
		printf(" catch %.3f s", seconds);
	}
	for (const auto& on : result.loopOn) {
		printf(" | loop on %.3f s, off %.3f s", on.first, on.second);
	}
	printf("\n");
}

int main(int argumentCount, char** arguments) {
	if (argumentCount != 4) {
		printf("Usage: looper_demo take-01-input.wav take-04-input.wav "
			"output-folder\n");
		return 1;
	}
	Audio take01;
	Audio take04;
	if (!readWav(arguments[1], take01) || !readWav(arguments[2], take04)) {
		printf("Could not read the takes\n");
		return 1;
	}
	std::string folder = arguments[3];
	float rate = take04.sampleRate;
	size_t frames = size_t(renderSeconds * rate);

	// Bar 1: kick on 1, snare on 3 (tosses), then two shakes. A hard
	// shake up to 0.75 s before a catch hides it (tried on 2, 1& and
	// 3&): the catch has to be 3 times the recent level (catchRatio).
	Audio bar1;
	bar1.sampleRate = rate;
	bar1.left.assign(frames, 0.0f);
	bar1.right.assign(frames, 0.0f);
	Gestures gestures;
	for (int toss = 0; toss < 2; toss++) {
		double hit = barStart(1) + 2.0 * toss * beatSeconds;
		place(bar1, take01, catchInTake01 - 0.40, catchInTake01 + 0.60,
			hit - 0.40, take01Scale);
		gestures.throws.push_back(hit - airTime);
	}
	for (int stroke = 0; stroke < 2; stroke++) {
		double slam = barStart(1) + (2.5 + stroke) * beatSeconds;
		place(bar1, take04, slamsInTake04[stroke] - 0.05,
			slamsInTake04[stroke] + 0.15, slam - 0.05, 1.0f, 0.05);
		gestures.shakes.push_back({slam - 0.03, slam + 0.10});
	}
	// Tap just before bar 2's 1; tap again on bar 5's beat 3.
	double startTap = barStart(2) - tapEarly;
	gestures.pedalDowns.push_back({startTap, startTap + tapLength});
	double stopTap = barStart(5) + 2.0 * beatSeconds;
	gestures.pedalDowns.push_back({stopTap, stopTap + tapLength});

	// The bed alone: no swirl after the tap.
	Result bed = perform(bar1, gestures);
	report("bed", bed);

	// The performance: swirl from the tap to the end of bar 6, and a
	// 1.5 s hold in bar 4.
	Audio full = bar1;
	place(full, take04, swirlInTake04,
		swirlInTake04 + (barStart(7) - barStart(2)), barStart(2), 1.0f);
	gestures.swirlFrom = barStart(2);
	gestures.swirlTo = barStart(7);
	gestures.pedalDowns.push_back({barStart(4), barStart(4) + 1.5});
	Result performance = perform(full, gestures);
	report("performance", performance);

	// Check the bed. Each repeat must be exactly one bar after the one
	// before (bars 3 and 4). Bar 2, the first repeat, must match bar 1 up
	// to the seam: past the seam (where the tap was) the loop plays the
	// moment just before bar 1, since the loop is the bar that ended at
	// the tap. Bar 2 also has bar 1's last live tails.
	size_t barFrames = size_t(llround(barSeconds * rate));
	size_t fade = size_t(config::loopFade * rate);
	size_t seam = size_t((startTap - barStart(1)) * rate) % barFrames;
	bool bedOk = true;
	for (int bar = 2; bar <= 4; bar++) {
		size_t start = size_t(barStart(bar) * rate);
		size_t end = start + barFrames;
		if (bar == 2) {
			end = start + seam - fade - 32;
		}
		double worst = 0.0;
		double energy = 0.0;
		double energyBefore = 0.0;
		for (size_t frame = start; frame < end; frame++) {
			float now = bed.left[frame];
			float before = bed.left[frame - barFrames];
			energy += now * now;
			energyBefore += before * before;
			worst = std::max(worst, double(fabsf(now - before)));
		}
		printf("bed bar %d vs bar %d: max difference %.2e, level %+.2f "
			"dB\n", bar, bar - 1, worst,
			10.0 * log10(energy / energyBefore));
		bedOk = bedOk && worst < 1e-3;
	}
	if (!bedOk) {
		printf("The bed does not repeat bar 1\n");
		return 1;
	}
	return writeFloat(folder + "/looper-demo-bed.wav", bed, rate)
		&& writeFloat(folder + "/looper-demo.wav", performance, rate)
		? 0 : 1;
}
