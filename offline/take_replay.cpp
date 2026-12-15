// take_replay.cpp
// Replays a recorded take through the instrument's own code (the headers
// in ../basket): the raw piezos come from
// take-NN-input.wav, and the pedal, tilt, shake and tosses from
// take-NN-sensors.csv. So a take can be heard with a voice that wasn't
// played: in take 01 the motion sensor sat still on the breadboard, so
// the rain never sounded.
//
// The audio path below copies render.cpp's; keep the two the same.
//
// Build:
//   clang++ -std=c++17 -O2 -I../basket \
//       take_replay.cpp -o take_replay
// Run:
//   ./take_replay take-input.wav take-sensors.csv output-folder \
//       [walk-start-seconds]
//
// Writes four files, each the length of the take:
//   replay-as-played.wav  what the Bela played: compare it with
//                         take-NN-output.wav to check the replay
//   dry-rice.wav          the dry rice voice alone: the "before"
//   rain.wav              the rain on all the way through, as if
//                         swirling (swirl at noSensorRain, never still);
//                         pedal, tilt, shake and tosses as logged
//   rain-note-walk.wav    the same, but the lead note steps through Hò,
//                         Xự, Xang, Xê and Cống, 4 s each, as if tilting
//                         (from walk-start-seconds; Hò before it)
//
// Not in the log, so fixed here: the shake's direction (half left-right,
// half front-back), and the FSR grip (off, as on the board). The pedal is
// in the log, so its taps loop (each adding a layer since 12-06, a double
// tap clearing) and its holds sustain as on the board (Looper.h); takes
// from before the loop (11-29) only had holds.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "Settings.h"
#include "DspTools.h"
#include "BurstRepair.h"
#include "Resonator.h"
#include "RainBank.h"
#include "GrainCloud.h"
#include "CatchDrums.h"
#include "Looper.h"
#include "wav_io.h"

// Bela's audio block size, so the per-block updates match the board.
const int framesPerBlock = 16;

// The rain's swirl level when it is forced on: the level the Bela uses
// when it has no motion sensor.
const float forcedSwirl = config::noSensorRain;

// The note walk: how long each note lasts, in seconds.
const float walkSecondsPerNote = 4.0f;

// The log doesn't keep the shake's direction: half of each.
const float shakeDirectionShare = 0.5f;

// The notes' tuning, in cents above Hò. Settings.h's by default; a
// program that includes this file can point it at another table (the
// practice samples render a tempered set to compare).
static const float* replayNoteCents = config::noteCents;

// Scales Settings.h's dryLevel, so a program that includes this file can
// try a quieter dry rice (the practice samples' dry options). 1 = as set.
static float replayDryScale = 1.0f;

// ---------------------------------------------------------------------------
// The sensor log
// ---------------------------------------------------------------------------

// One row of the sensor log (100 a second).
struct LogRow {
	unsigned long long frame = 0;
	bool pedal = false;
	bool sensor = false;
	float swirl = 0.0f;
	float shake = 0.0f;
	float pan = 0.0f;
	float distance = 0.0f;
	int note = 0;
	bool still = false;
	bool thrown = false;
	bool caught = false;
};

static std::vector<std::string> splitCsvLine(const std::string& line) {
	std::vector<std::string> fields;
	std::string field;
	std::istringstream stream(line);
	while (std::getline(stream, field, ',')) {
		fields.push_back(field);
	}
	// getline drops the empty field after a trailing comma.
	if (!line.empty() && line.back() == ',') {
		fields.push_back("");
	}
	return fields;
}

static int findColumn(const std::vector<std::string>& header,
	const std::string& name) {
	for (size_t column = 0; column < header.size(); column++) {
		if (header[column] == name) {
			return int(column);
		}
	}
	return -1;
}

// An empty field (no sensor reading) counts as 0.
static float fieldNumber(const std::vector<std::string>& fields,
	int column) {
	if (column < 0 || column >= int(fields.size())) {
		return 0.0f;
	}
	if (fields[column].empty()) {
		return 0.0f;
	}
	return strtof(fields[column].c_str(), nullptr);
}

static bool readLog(const std::string& path, float sampleRate,
	std::vector<LogRow>& rows) {
	std::ifstream file(path);
	std::string line;
	if (!std::getline(file, line)) {
		return false;
	}
	std::vector<std::string> header = splitCsvLine(line);
	int timeColumn = findColumn(header, "time_s");
	int pedalColumn = findColumn(header, "pedal");
	int sensorColumn = findColumn(header, "sensor");
	int swirlColumn = findColumn(header, "swirl");
	int shakeColumn = findColumn(header, "shake");
	int panColumn = findColumn(header, "pan");
	int distanceColumn = findColumn(header, "distance");
	int noteColumn = findColumn(header, "note");
	int stillColumn = findColumn(header, "still");
	int thrownColumn = findColumn(header, "thrown");
	int caughtColumn = findColumn(header, "caught");
	if (timeColumn < 0 || thrownColumn < 0 || caughtColumn < 0) {
		return false;
	}
	while (std::getline(file, line)) {
		std::vector<std::string> fields = splitCsvLine(line);
		LogRow row;
		double seconds = fieldNumber(fields, timeColumn);
		row.frame = (unsigned long long)llround(seconds * sampleRate);
		row.pedal = fieldNumber(fields, pedalColumn) > 0.5f;
		row.sensor = fieldNumber(fields, sensorColumn) > 0.5f;
		row.swirl = fieldNumber(fields, swirlColumn);
		row.shake = fieldNumber(fields, shakeColumn);
		row.pan = fieldNumber(fields, panColumn);
		row.distance = fieldNumber(fields, distanceColumn);
		row.note = int(fieldNumber(fields, noteColumn));
		row.still = fieldNumber(fields, stillColumn) > 0.5f;
		row.thrown = fieldNumber(fields, thrownColumn) > 0.5f;
		row.caught = fieldNumber(fields, caughtColumn) > 0.5f;
		rows.push_back(row);
	}
	return !rows.empty();
}

// ---------------------------------------------------------------------------
// The instrument (render.cpp's audio path)
// ---------------------------------------------------------------------------

// What the motion task and the pedal hand the audio thread on the Bela.
struct MotionValues {
	bool sensorFound = false;
	float swirl = 0.0f;
	float shake = 0.0f;
	float leftRight = 0.0f;
	float frontBack = 0.0f;
	float pan = 0.0f;
	float distance = 0.0f;
	int leadNote = 0;
	bool still = false;
	bool pedalHeld = false;
	// A throw stores the frame it happened at, then counts up.
	unsigned long long throwFrame = 0;
	unsigned int throwCount = 0;
};

static void applyRow(const LogRow& row, MotionValues& values) {
	values.pedalHeld = row.pedal;
	values.sensorFound = row.sensor;
	if (!row.sensor) {
		return;
	}
	values.swirl = row.swirl;
	values.shake = row.shake;
	values.leftRight = shakeDirectionShare;
	values.frontBack = shakeDirectionShare;
	values.pan = row.pan;
	values.distance = row.distance;
	values.leadNote = row.note;
	values.still = row.still;
	if (row.thrown) {
		values.throwFrame = row.frame;
		values.throwCount++;
	}
}

class Instrument {
public:
	void setup(float rate) {
		sampleRate = rate;
		float blocksPerSecond = rate / float(framesPerBlock);
		framesPerMotionReading = int(rate / config::imuRate);
		sensorBuzzRepair.setup();
		baseInputFilter.setup(config::inputHighPass, rate);
		wallInputFilter.setup(config::inputHighPass, rate);
		baseHumFilter.setup(config::humHighPass, rate);
		wallHumFilter.setup(config::humHighPass, rate);

		// The ngũ cung notes: the base piezo at Hò's octave, the wall
		// higher.
		float baseNotes[config::noteCount];
		float wallNotes[config::noteCount];
		for (int note = 0; note < config::noteCount; note++) {
			float ratio = powf(2.0f, replayNoteCents[note] / 1200.0f);
			baseNotes[note] = config::hoFrequency * ratio;
			wallNotes[note] = config::wallOctave * baseNotes[note];
		}
		baseBank.setup(baseNotes, config::noteCount, rate,
			blocksPerSecond);
		wallBank.setup(wallNotes, config::noteCount, rate,
			blocksPerSecond);
		baseTail.setup(baseNotes, config::noteCount, rate,
			blocksPerSecond);
		wallTail.setup(wallNotes, config::noteCount, rate,
			blocksPerSecond);
		hissFilter.setup(config::hissDullCutoff, rate);
		shakerHighPass.setup(config::shakerHighPass, rate);
		shakerLowPass.setup(config::shakerNearCutoff, rate);
		grainCloud.setup(rate);
		catchDrums.setup(rate);
		catchFastEnvelope.setup(0.0005f, 0.02f, rate, 0.0f);
		catchSlowEnvelope.setup(0.03f, 0.3f, rate, 0.0f);

		swirlControl.setup(config::swirlRise, config::swirlFall,
			blocksPerSecond, 0.0f);
		shakeControl.setup(config::shakeRise, config::shakeFall,
			blocksPerSecond, 0.0f);
		panControl.setup(config::panResponse, config::panResponse,
			blocksPerSecond, 0.0f);
		distanceControl.setup(config::panResponse, config::panResponse,
			blocksPerSecond, 0.0f);
		leftRightControl.setup(config::directionResponse,
			config::directionResponse, blocksPerSecond, 0.0f);
		frontBackControl.setup(config::directionResponse,
			config::directionResponse, blocksPerSecond, 0.0f);
		ringTimeControl.setup(config::ringTimeRise, config::ringTimeFall,
			blocksPerSecond, RainBank::normalRingTime());
		cloudControl.setup(config::cloudFadeIn, config::cloudFadeOut,
			blocksPerSecond, 0.0f);
		settleControl.setup(0.1f, config::settleTime, blocksPerSecond,
			1.0f);
		gripControl.setup(config::gripResponse, config::gripResponse,
			blocksPerSecond, 0.0f);

		// The logged pedal is the debounced one, late by the debounce.
		int debounceBlocks = int(config::pedalDebounceTime
			* blocksPerSecond) + 1;
		pedalTaps.setup(rate, framesPerBlock,
			debounceBlocks * framesPerBlock);
		looper.setup(rate);
	}

	// Once per block, before its samples.
	void startBlock(const MotionValues& values) {
		scheduleMotionReading(values.sensorFound);
		pedalTaps.update(values.pedalHeld);
		if (pedalTaps.doubleTapped()) {
			looper.clear();
		} else if (pedalTaps.tapped()) {
			looper.tap(pedalTaps.framesSincePress());
		}
		updateControls(values);
		checkForThrow(values);
		catchDrums.updateBlock(framesPerBlock);
	}

	// One frame: the raw piezos in, the stereo output out. dryOnly
	// leaves out every voice but the dry rice.
	void processFrame(float rawBase, float rawWall, unsigned long long now,
		bool dryOnly, float& outputLeft, float& outputRight) {
		// The sensor's buzz rebuilt away (BurstRepair.h), delayFrames late.
		float repairedBase = rawBase;
		float repairedWall = rawWall;
		if (config::burstRepair) {
			sensorBuzzRepair.process(rawBase, rawWall, repairedBase,
				repairedWall);
		}
		float base = baseInputFilter.process(config::inputGain
			* repairedBase);
		float wall = wallInputFilter.process(config::inputGain
			* repairedWall);
		// The catch and its drums hear the full low end: the thump.
		// Every other voice loses the mains hum and handling rumble.
		float thump = base + wall;
		if (config::humCut) {
			base = baseHumFilter.process(base);
			wall = wallHumFilter.process(wall);
		}
		float rice = base + wall;

		// Dry rice: the base on the left, the wall on the right. The
		// dry-only replay is the "before", so it is never ducked.
		float dryGain = dryOnly ? 1.0f : block.dryGain;
		float dryLevel = config::dryLevel * replayDryScale * dryGain;
		float left = dryLevel * (base + config::dryCrossfeed * wall);
		float right = dryLevel
			* (wall + config::dryCrossfeed * base);
		if (dryOnly) {
			outputLeft = tanhf(config::masterLevel * left);
			outputRight = tanhf(config::masterLevel * right);
			return;
		}

		// Hold: the grain cloud, silent unless the pedal is (or was) down.
		grainCloud.write(rice);
		float cloudLeft = 0.0f;
		float cloudRight = 0.0f;
		if (block.cloudActive) {
			grainCloud.process(cloudLeft, cloudRight);
			cloudLeft *= block.cloudGain;
			cloudRight *= block.cloudGain;
		}
		float cloudMono = 0.5f * (cloudLeft + cloudRight);
		left += config::cloudLevel * cloudLeft;
		right += config::cloudLevel * cloudRight;

		// Rain: the rice, and the cloud, ringing on the ngũ cung notes.
		float baseRain = block.rainExcitation * base + cloudMono;
		float wallRain = block.rainExcitation * wall + cloudMono;
		float baseRing = baseBank.process(baseRain);
		float wallRing = wallBank.process(wallRain);
		float hiss = block.hissGain * hissFilter.process(rice);
		left += config::rainLevel * block.ringGain * baseRing + hiss;
		right += config::rainLevel * block.ringGain * wallRing + hiss;

		// Shaker: the rice's high end, placed by the shake.
		float shaker = block.shakerGain
			* shakerLowPass.process(shakerHighPass.process(rice));
		left += block.shakerLeft * shaker;
		right += block.shakerRight * shaker;

		// Beat: after a throw, the catch's thump becomes a drum.
		float fast = catchFastEnvelope.process(fabsf(thump));
		float slow = catchSlowEnvelope.process(fabsf(thump));
		listenForCatch(now, fast, slow);
		float drum = config::drumLevel * catchDrums.process(thump);
		left += drum;
		right += drum;

		// Rain tail: the same notes ringing for rainTailTime. It goes into
		// the loop with the voices above (rainTailInLoop), or is added
		// after the loop.
		float tailLeft = 0.0f;
		float tailRight = 0.0f;
		if (config::rainTail) {
			float tailLevel = config::rainLevel * config::rainTailLevel;
			tailLeft = tailLevel * baseTail.process(baseRain);
			tailRight = tailLevel * wallTail.process(wallRain);
		}
		if (config::rainTailInLoop) {
			left += tailLeft;
			right += tailRight;
		}

		// Loop: the bars before the last tap, repeating. Everything
		// above is kept for the next loop, but never the loop itself.
		if (config::looper) {
			float loopLeft = 0.0f;
			float loopRight = 0.0f;
			looper.process(left, right, loopLeft, loopRight);
			left += config::loopLevel * loopLeft;
			right += config::loopLevel * loopRight;
		}

		// The rain tail, when it stays out of the loop.
		if (!config::rainTailInLoop) {
			left += tailLeft;
			right += tailRight;
		}

		// Soft clip, so a loud moment bends instead of cracking.
		outputLeft = tanhf(config::masterLevel * left);
		outputRight = tanhf(config::masterLevel * right);
	}

	// The frames the catches were heard at.
	std::vector<unsigned long long> catchFrames;

	bool loopPlaying() const {
		return looper.playing();
	}

	bool holding() const {
		return pedalTaps.holding();
	}

private:
	// Values worked out once per block and used for every sample in it.
	struct BlockValues {
		float rainExcitation = 0.0f;
		float hissGain = 0.0f;
		float ringGain = 1.0f;
		float cloudGain = 0.0f;
		bool cloudActive = false;
		float shakerGain = 0.0f;
		float shakerLeft = 0.7071f;
		float shakerRight = 0.7071f;
		float dryGain = 1.0f;
	};

	// The board reads the motion sensor every framesPerMotionReading
	// frames, checked once per block; each reading's buzz is repaired.
	void scheduleMotionReading(bool sensorFound) {
		framesUntilMotionReading -= framesPerBlock;
		if (framesUntilMotionReading > 0) {
			return;
		}
		framesUntilMotionReading += framesPerMotionReading;
		if (config::burstRepair && sensorFound) {
			sensorBuzzRepair.readingScheduled();
		}
	}

	void updateControls(const MotionValues& values) {
		float swirlTarget = config::noSensorRain;
		float shakeTarget = 0.0f;
		int leadNote = 0;
		bool still = false;
		if (values.sensorFound) {
			swirlTarget = values.swirl;
			shakeTarget = values.shake;
			leadNote = values.leadNote;
			still = values.still;
		}
		float swirl = swirlControl.process(swirlTarget);
		float shake = shakeControl.process(shakeTarget);
		float leftRight = leftRightControl.process(values.leftRight);
		float frontBack = frontBackControl.process(values.frontBack);
		float pan = leftRight * panControl.process(values.pan);
		float distance = frontBack
			* distanceControl.process(values.distance);

		// Rain: moving the basket (any movement, or only a swirl: see
		// rainOnAnyMotion) excites the combs. Swirling harder is brighter.
		float rainExcitation = swirl;
		if (values.sensorFound) {
			float rainMotion = swirl;
			if (config::rainOnAnyMotion) {
				rainMotion = swirl + shake;
			}
			rainExcitation = fminf(rainMotion / config::rainFullMotion,
				1.0f);
		}
		block.rainExcitation = rainExcitation;
		block.hissGain = swirl * config::hissLevel;
		float brightRatio = config::hissBrightCutoff
			/ config::hissDullCutoff;
		hissFilter.setCutoff(config::hissDullCutoff
			* powf(brightRatio, swirl));

		// Hold (the pedal held for longer than a tap): longer rings, and
		// the grain cloud freezes and fades in.
		bool holding = pedalTaps.holding();
		float ringTarget = RainBank::normalRingTime();
		if (holding) {
			ringTarget = config::heldRingTime;
		}
		float ringTime = ringTimeControl.process(ringTarget);
		baseBank.setRingTime(ringTime);
		wallBank.setRingTime(ringTime);
		baseBank.setLeadNote(leadNote, config::otherNotesLevel);
		wallBank.setLeadNote(leadNote, config::otherNotesLevel);
		baseTail.setLeadNote(leadNote, config::otherNotesLevel);
		wallTail.setLeadNote(leadNote, config::otherNotesLevel);
		float cloudTarget = 0.0f;
		if (holding) {
			cloudTarget = 1.0f;
		}
		float cloud = cloudControl.process(cloudTarget);
		// Stay frozen while the cloud fades out after the pedal comes up.
		grainCloud.setFrozen(holding || cloud > 0.0f);
		block.cloudActive = cloud > 0.0f;

		// Dry rice: it steps aside as the swirl rises and while the pedal is
		// held, and comes back as they ease off.
		block.dryGain = 1.0f;
		if (config::dryDuck) {
			float swirlDuck = 0.0f;
			if (values.sensorFound) {
				swirlDuck = smoothStep(config::dryDuckStart,
					config::dryDuckFull, swirl);
			}
			block.dryGain = (1.0f - swirlDuck) * (1.0f - cloud);
		}

		// Holding still lets the held sound settle; no grip on the board.
		float settleTarget = 1.0f;
		if (still) {
			settleTarget = 0.0f;
		}
		float settle = settleControl.process(settleTarget);
		float swell = 1.0f + config::gripSwell * gripControl.process(0.0f);
		block.cloudGain = cloud * settle * swell;
		block.ringGain = settle;
		if (holding) {
			block.ringGain = settle * swell;
		}

		// Shaker: a front-back shake sets brightness and level (near is
		// bright), a left-right shake sets the pan.
		float farShare = 0.5f + 0.5f * distance;
		float farRatio = config::shakerFarCutoff / config::shakerNearCutoff;
		shakerLowPass.setCutoff(config::shakerNearCutoff
			* powf(farRatio, farShare));
		float distanceLevel = 1.0f
			+ (config::shakerFarLevel - 1.0f) * farShare;
		block.shakerGain = shake * config::shakerLevel * distanceLevel;
		float panAngle = (pan + 1.0f) * 0.25f * pi;
		block.shakerLeft = cosf(panAngle);
		block.shakerRight = sinf(panAngle);
	}

	// A throw starts listening for the catch.
	void checkForThrow(const MotionValues& values) {
		if (values.throwCount == throwsSeen) {
			return;
		}
		throwsSeen = values.throwCount;
		unsigned long long frame = values.throwFrame;
		unsigned long long cooldown =
			(unsigned long long)(config::catchCooldown * sampleRate);
		bool justCaught = lastCatchFrame != 0
			&& frame < lastCatchFrame + cooldown;
		if (justCaught) {
			return;
		}
		waitingForCatch = true;
		throwStartFrame = frame;
	}

	bool chooseSnare(float height) {
		if (config::drumChoice == config::DrumChoice::ByHeight) {
			return height < config::kickHeight;
		}
		bool snare = nextIsSnare;
		nextIsSnare = !nextIsSnare;
		return snare;
	}

	// After a throw, the first sudden piezo hit is the catch.
	void listenForCatch(unsigned long long now, float fast, float slow) {
		if (!waitingForCatch) {
			return;
		}
		float airTime = float(now - throwStartFrame) / sampleRate;
		if (airTime > config::longestAirTime) {
			waitingForCatch = false;
			return;
		}
		if (airTime < config::shortestAirTime) {
			return;
		}
		bool loudEnough = fast > config::catchFloor;
		bool sudden = fast > config::catchRatio * slow;
		if (!loudEnough || !sudden) {
			return;
		}
		waitingForCatch = false;
		lastCatchFrame = now;
		float height = 9.81f * airTime * airTime / 8.0f;
		float heightShare = clampValue(height / config::fullHitHeight,
			0.0f, 1.0f);
		float size = 0.3f + 0.7f * heightShare;
		catchDrums.trigger(chooseSnare(height), size, fast);
		catchFrames.push_back(now);
	}

	float sampleRate = 44100.0f;
	BlockValues block;

	int framesPerMotionReading = 441;
	int framesUntilMotionReading = 0;
	BurstRepair sensorBuzzRepair;
	HighPass baseInputFilter;
	HighPass wallInputFilter;
	SteepHighPass baseHumFilter;
	SteepHighPass wallHumFilter;
	RainBank baseBank;
	RainBank wallBank;
	// The rain's long tail (rainTail).
	RainTail baseTail;
	RainTail wallTail;
	LowPass hissFilter;
	HighPass shakerHighPass;
	LowPass shakerLowPass;
	GrainCloud grainCloud;
	Looper looper;
	PedalTaps pedalTaps;
	CatchDrums catchDrums;
	Smoother catchFastEnvelope;
	Smoother catchSlowEnvelope;

	bool waitingForCatch = false;
	unsigned long long throwStartFrame = 0;
	unsigned long long lastCatchFrame = 0;
	unsigned int throwsSeen = 0;
	bool nextIsSnare = false;

	Smoother swirlControl;
	Smoother shakeControl;
	Smoother panControl;
	Smoother distanceControl;
	Smoother leftRightControl;
	Smoother frontBackControl;
	Smoother ringTimeControl;
	LinearFade cloudControl;
	LinearFade settleControl;
	Smoother gripControl;
};

// ---------------------------------------------------------------------------
// The replays
// ---------------------------------------------------------------------------

struct ReplayPlan {
	const char* fileName;
	// Only the dry rice voice.
	bool dryOnly;
	// The rain on all the way through: swirl at forcedSwirl, never
	// still.
	bool rainOn;
	// The lead note steps through the five notes instead of the log's.
	bool walkNotes;
};

static bool replay(const Audio& input, const std::vector<LogRow>& rows,
	const ReplayPlan& plan, float walkStartSeconds,
	const std::string& folder) {
	float rate = input.sampleRate;
	Instrument instrument;
	instrument.setup(rate);
	MotionValues logged;
	size_t nextRow = 0;
	size_t frames = input.left.size();
	std::vector<float> left(frames, 0.0f);
	std::vector<float> right(frames, 0.0f);
	size_t framesPerNote = size_t(walkSecondsPerNote * rate);
	size_t walkStartFrame = size_t(walkStartSeconds * rate);

	for (size_t blockStart = 0; blockStart < frames;
		blockStart += framesPerBlock) {
		// A row is written by the motion task, which the audio thread
		// hears from its next block.
		while (nextRow < rows.size() && rows[nextRow].frame < blockStart) {
			applyRow(rows[nextRow], logged);
			nextRow++;
		}
		MotionValues values = logged;
		if (plan.rainOn) {
			values.swirl = forcedSwirl;
			values.still = false;
		}
		if (plan.walkNotes) {
			// Hò until the walk starts, then the next note every step.
			values.leadNote = 0;
			if (blockStart >= walkStartFrame) {
				size_t step = (blockStart - walkStartFrame) / framesPerNote;
				values.leadNote = int(step % config::noteCount);
			}
		}
		instrument.startBlock(values);
		size_t blockEnd = std::min(blockStart + framesPerBlock, frames);
		for (size_t frame = blockStart; frame < blockEnd; frame++) {
			instrument.processFrame(input.left[frame], input.right[frame],
				frame, plan.dryOnly, left[frame], right[frame]);
		}
	}

	std::string path = folder + "/" + plan.fileName;
	if (!writeWav(path, left, right, rate)) {
		printf("Could not write %s\n", path.c_str());
		return false;
	}
	printf("Wrote %s", path.c_str());
	for (unsigned long long frame : instrument.catchFrames) {
		printf(" | catch at %.2f s", double(frame) / rate);
	}
	printf("\n");
	return true;
}

// practice_samples.cpp includes this file for the instrument and brings
// its own main.
#ifndef TAKE_REPLAY_NO_MAIN
int main(int argumentCount, char** arguments) {
	if (argumentCount != 4 && argumentCount != 5) {
		printf("Usage: take_replay take-input.wav take-sensors.csv "
			"output-folder [walk-start-seconds]\n");
		return 1;
	}
	float walkStartSeconds = 0.0f;
	if (argumentCount == 5) {
		walkStartSeconds = strtof(arguments[4], nullptr);
	}
	printf("Rain: %s, ringing %.2f s (%.1f s with the pedal)\n",
		RainBank::soundName(), RainBank::normalRingTime(),
		config::heldRingTime);
	Audio input;
	if (!readWav(arguments[1], input)) {
		printf("Could not read %s\n", arguments[1]);
		return 1;
	}
	std::vector<LogRow> rows;
	if (!readLog(arguments[2], input.sampleRate, rows)) {
		printf("Could not read %s\n", arguments[2]);
		return 1;
	}
	for (const LogRow& row : rows) {
		if (row.caught) {
			printf("The Bela heard a catch at %.2f s\n",
				double(row.frame) / input.sampleRate);
		}
	}

	const ReplayPlan plans[] = {
		{"replay-as-played.wav", false, false, false},
		{"dry-rice.wav", true, false, false},
		{"rain.wav", false, true, false},
		{"rain-note-walk.wav", false, true, true},
	};
	for (const ReplayPlan& plan : plans) {
		if (!replay(input, rows, plan, walkStartSeconds, arguments[3])) {
			return 1;
		}
	}
	return 0;
}
#endif
