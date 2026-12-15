// render.cpp
// The winnowing-basket instrument (ECS742P), on a Bela Gem Stereo.
//
// Rice in a bamboo basket is the only sound source. Two piezos pick it up,
// and the Bela turns it into five voices that you layer by playing:
//   dry rice  always in the mix (base piezo left, wall piezo right);
//   rain      swirl: every grain rings a ngũ cung note, tilt picks it;
//   shaker    shake: follows your arms left-right, or near-far;
//   beat      toss: the catch's own thump becomes a kick or a snare;
//   hold      hold the pedal: everything ringing sustains, and grains
//             freeze;
//   loop      tap the pedal: the bar you just played repeats, in time.
// A motion sensor (MPU-6050) tells the gestures apart. Wiring, testing
// and tuning are in README.md; the numbers to tune are in Settings.h.
// Every run is recorded as a take: the output, the raw piezos, and a log
// of the motion sensor, gestures, pedal and catches.

#include <Bela.h>
#include <atomic>
#include <cmath>
#include "Settings.h"
#include "DspTools.h"
#include "BurstRepair.h"
#include "Resonator.h"
#include "RainBank.h"
#include "GrainCloud.h"
#include "CatchDrums.h"
#include "Looper.h"
#include "MotionSensor.h"
#include "Gestures.h"
#include "Recorder.h"
#include "SensorLog.h"

// ---------------------------------------------------------------------------
// Shared between the motion task and the audio thread
// ---------------------------------------------------------------------------

// The motion task writes these about 100 times a second, and the audio
// thread reads them once per block. Atomics keep each value whole.
struct SharedValues {
	std::atomic<bool> sensorFound{false};
	std::atomic<float> swirl{0.0f};
	std::atomic<float> shake{0.0f};
	std::atomic<float> leftRight{0.0f};
	std::atomic<float> frontBack{0.0f};
	std::atomic<float> pan{0.0f};
	std::atomic<float> distance{0.0f};
	std::atomic<int> leadNote{0};
	std::atomic<bool> still{false};
	// A throw stores the audio frame it happened at, then counts up.
	std::atomic<unsigned long long> throwFrame{0};
	std::atomic<unsigned int> throwCount{0};
	// Written by the audio thread, for the motion task and the printout.
	std::atomic<unsigned long long> framesElapsed{0};
	std::atomic<bool> pedalHeld{false};
	std::atomic<bool> loopPlaying{false};
	std::atomic<int> loopLayers{0};
	std::atomic<float> inputPeak{0.0f};
	std::atomic<float> lastAirTime{0.0f};
	std::atomic<unsigned int> catchCount{0};
	// The loudest raw piezo samples since the last sensor log row.
	std::atomic<float> logPeakBase{0.0f};
	std::atomic<float> logPeakWall{0.0f};
};

SharedValues shared;
float sampleRate = 44100.0f;

// Records each run as a take (see Recorder.h, SensorLog.h, Settings.h).
Recorder recorder;
SensorLog sensorLog;
unsigned int catchesLogged = 0;

// ---------------------------------------------------------------------------
// Motion task: runs outside the audio thread, because I2C is slow
// ---------------------------------------------------------------------------

MotionSensor motionSensor;
GestureTracker gestureTracker;
AuxiliaryTask motionTask;
int sensorBus = config::imuBus;
int motionFailures = 0;
int reconnectCountdown = 0;
int printCountdown = 0;

const char* noteNames[config::noteCount] = {
	"Hò", "Xự", "Xang", "Xê", "Cống"
};

// The pedal, input level and last toss, which don't need the sensor.
void printAudioReadings() {
	const char* pedalState = "up";
	if (shared.pedalHeld.load()) {
		pedalState = "held";
	}
	char loopState[32] = "off";
	if (shared.loopPlaying.load()) {
		int layers = shared.loopLayers.load();
		snprintf(loopState, sizeof(loopState), "on, %d layer%s", layers,
			layers == 1 ? "" : "s");
	}
	float airTime = shared.lastAirTime.load();
	float heightCentimetres = 100.0f * 9.81f * airTime * airTime / 8.0f;
	if (recorder.isRecording()) {
		rt_printf("rec take %02d %3.0f s | ", recorder.takeNumber(),
			recorder.secondsRecorded());
	}
	rt_printf("pedal %s | loop %s | input peak %.3f | last toss %.2f s "
		"(%.0f cm)\n", pedalState, loopState, shared.inputPeak.load(),
		airTime, heightCentimetres);
	shared.inputPeak = 0.0f;
}

void printReadings(const GestureReading& reading) {
	rt_printf("tilt %4.1f deg | raw lean %3.0f deg | note %s | "
		"gravity z %+.2f\n", reading.tiltAngle, reading.rawLeanAngle,
		noteNames[reading.leadNote], reading.gravityZ);
	const char* stillState = "no";
	if (reading.still) {
		stillState = "yes";
	}
	rt_printf("motion %.2f | round %.2f | axis %3.0f deg | pan %+.2f | "
		"far %+.2f | still %s\n", reading.motion, reading.roundness,
		reading.axisAngle, reading.pan, reading.distance, stillState);
	printAudioReadings();
}

// One row of the sensor log, with what the audio thread saw since the
// last row.
void logRow(bool hasReading, const GestureReading& reading) {
	AudioSnapshot audio;
	double frames = double(shared.framesElapsed.load());
	audio.seconds = float(frames / double(sampleRate));
	audio.pedalHeld = shared.pedalHeld.load();
	audio.peakBase = shared.logPeakBase.exchange(0.0f);
	audio.peakWall = shared.logPeakWall.exchange(0.0f);
	unsigned int catches = shared.catchCount.load();
	if (catches != catchesLogged) {
		catchesLogged = catches;
		audio.caught = true;
		audio.airTime = shared.lastAirTime.load();
	}
	sensorLog.write(audio, hasReading, reading);
}

void printLevel() {
	rt_printf("Levelled the motion sensor: up was its (%+.2f, %+.2f, "
		"%+.2f), gravity %.2f g\n", gestureTracker.upX(),
		gestureTracker.upY(), gestureTracker.upZ(),
		gestureTracker.levelGravity());
	if (fabsf(gestureTracker.levelGravity() - 1.0f) > 0.15f) {
		rt_printf("It moved while levelling: press Stop, then Run again "
			"with the basket flat and still.\n");
	}
}

// While no sensor is connected, try again once a second.
void reconnectSensor() {
	reconnectCountdown--;
	if (reconnectCountdown > 0) {
		return;
	}
	reconnectCountdown = int(config::imuRate);
	if (motionSensor.open(sensorBus, config::imuAddress)) {
		sensorBus = motionSensor.bus();
		shared.sensorFound = true;
		rt_printf("Motion sensor found on I2C bus %d\n", sensorBus);
		return;
	}
	if (config::printReadings) {
		rt_printf("No motion sensor | ");
		printAudioReadings();
	}
}

void readMotion(void*) {
	if (!motionSensor.isOpen()) {
		reconnectSensor();
		logRow(false, GestureReading());
		return;
	}
	MotionSample sample;
	if (!motionSensor.read(sample)) {
		logRow(false, GestureReading());
		// Half a second of failed reads: the cable is probably out.
		motionFailures++;
		if (motionFailures >= int(config::imuRate / 2.0f)) {
			motionSensor.close();
			shared.sensorFound = false;
			motionFailures = 0;
			rt_printf("Motion sensor lost. Retrying every second.\n");
		}
		return;
	}
	motionFailures = 0;

	GestureReading reading = gestureTracker.update(sample);
	shared.swirl = reading.swirl;
	shared.shake = reading.shake;
	shared.leftRight = reading.leftRight;
	shared.frontBack = reading.frontBack;
	shared.pan = reading.pan;
	shared.distance = reading.distance;
	shared.leadNote = reading.leadNote;
	shared.still = reading.still;
	if (reading.thrown) {
		shared.throwFrame = shared.framesElapsed.load();
		shared.throwCount++;
	}
	logRow(true, reading);
	if (reading.justLevelled) {
		printLevel();
	}

	if (!config::printReadings) {
		return;
	}
	printCountdown--;
	if (printCountdown <= 0) {
		printCountdown = int(config::imuRate / 2.0f);
		printReadings(reading);
	}
}

// ---------------------------------------------------------------------------
// Audio
// ---------------------------------------------------------------------------

int baseChannel = 0;
int wallChannel = 1;
int framesPerMotionReading = 441;
int framesUntilMotionReading = 0;

// Inputs.
BurstRepair sensorBuzzRepair;
HighPass baseInputFilter;
HighPass wallInputFilter;
SteepHighPass baseHumFilter;
SteepHighPass wallHumFilter;

// Rain.
RainBank baseBank;
RainBank wallBank;
// The rain's long tail (rainTail).
RainTail baseTail;
RainTail wallTail;
LowPass hissFilter;

// Shaker.
HighPass shakerHighPass;
LowPass shakerLowPass;

// Hold.
GrainCloud grainCloud;

// Loop.
Looper looper;

// Beat.
CatchDrums catchDrums;
Smoother catchFastEnvelope;
Smoother catchSlowEnvelope;
bool waitingForCatch = false;
unsigned long long throwStartFrame = 0;
unsigned long long lastCatchFrame = 0;
unsigned int throwsSeen = 0;
bool nextIsSnare = false;

// Controls, smoothed once per block.
Debouncer pedal;
PedalTaps pedalTaps;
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

BlockValues block;

void scheduleMotionReading(int frames) {
	framesUntilMotionReading -= frames;
	if (framesUntilMotionReading > 0) {
		return;
	}
	framesUntilMotionReading += framesPerMotionReading;
	Bela_scheduleAuxiliaryTask(motionTask);
	// The reading's buzz lands a few blocks from now: mark it for repair.
	if (config::burstRepair && shared.sensorFound.load()) {
		sensorBuzzRepair.readingScheduled();
	}
}

bool readPedal(BelaContext* context) {
	if (context->digitalFrames == 0) {
		return false;
	}
	bool pressed = digitalRead(context, 0, config::pedalPin) != 0;
	if (config::pedalInverted) {
		pressed = !pressed;
	}
	bool held = pedal.process(pressed);
	shared.pedalHeld = held;
	return held;
}

// The FSR squeeze, 0 to 1.
float readGrip(BelaContext* context) {
	if (!config::useFsr || context->analogFrames == 0) {
		return 0.0f;
	}
	if (int(context->analogInChannels) <= config::fsrChannel) {
		return 0.0f;
	}
	float reading = analogRead(context, 0, config::fsrChannel);
	return clampValue(reading / config::fsrFullScale, 0.0f, 1.0f);
}

// A throw from the motion task starts listening for the catch.
void checkForThrow() {
	unsigned int throws = shared.throwCount.load();
	if (throws == throwsSeen) {
		return;
	}
	throwsSeen = throws;
	unsigned long long frame = shared.throwFrame.load();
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
	// The rice rises for half the air time and falls for the other half,
	// so the height is h = g (t/2)^2 / 2 = g t^2 / 8.
	float height = 9.81f * airTime * airTime / 8.0f;
	float heightShare = clampValue(height / config::fullHitHeight,
		0.0f, 1.0f);
	float size = 0.3f + 0.7f * heightShare;
	catchDrums.trigger(chooseSnare(height), size, fast);
	shared.lastAirTime = airTime;
	shared.catchCount++;
}

// holding: the pedal held for longer than a tap.
void updateControls(bool holding, float grip) {
	bool sensorFound = shared.sensorFound.load();
	float swirlTarget = config::noSensorRain;
	float shakeTarget = 0.0f;
	int leadNote = 0;
	bool still = false;
	if (sensorFound) {
		swirlTarget = shared.swirl.load();
		shakeTarget = shared.shake.load();
		leadNote = shared.leadNote.load();
		still = shared.still.load();
	}
	float swirl = swirlControl.process(swirlTarget);
	float shake = shakeControl.process(shakeTarget);
	float leftRight = leftRightControl.process(shared.leftRight.load());
	float frontBack = frontBackControl.process(shared.frontBack.load());
	float pan = leftRight * panControl.process(shared.pan.load());
	float distance = frontBack
		* distanceControl.process(shared.distance.load());

	// Rain: moving the basket (any movement, or only a swirl: see
	// rainOnAnyMotion) excites the resonators. Swirling harder is brighter.
	float rainExcitation = swirl;
	if (sensorFound) {
		float rainMotion = swirl;
		if (config::rainOnAnyMotion) {
			rainMotion = swirl + shake;
		}
		rainExcitation = fminf(rainMotion / config::rainFullMotion, 1.0f);
	}
	block.rainExcitation = rainExcitation;
	block.hissGain = swirl * config::hissLevel;
	float brightRatio = config::hissBrightCutoff / config::hissDullCutoff;
	hissFilter.setCutoff(config::hissDullCutoff * powf(brightRatio, swirl));

	// Hold: longer rings, and the grain cloud freezes and fades in.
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
		if (sensorFound) {
			swirlDuck = smoothStep(config::dryDuckStart,
				config::dryDuckFull, swirl);
		}
		block.dryGain = (1.0f - swirlDuck) * (1.0f - cloud);
	}

	// Holding still lets the held sound settle; the grip swells it.
	float settleTarget = 1.0f;
	if (still) {
		settleTarget = 0.0f;
	}
	float settle = settleControl.process(settleTarget);
	float swell = 1.0f + config::gripSwell * gripControl.process(grip);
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
	float distanceLevel = 1.0f + (config::shakerFarLevel - 1.0f) * farShare;
	block.shakerGain = shake * config::shakerLevel * distanceLevel;
	float panAngle = (pan + 1.0f) * 0.25f * pi;
	block.shakerLeft = cosf(panAngle);
	block.shakerRight = sinf(panAngle);
}

bool setup(BelaContext* context, void* userData) {
	sampleRate = context->audioSampleRate;
	float blocksPerSecond = sampleRate / float(context->audioFrames);

	if (context->audioInChannels < 1 || context->audioOutChannels < 1) {
		printf("This project needs audio inputs and outputs\n");
		return false;
	}
	baseChannel = config::piezoBaseChannel;
	wallChannel = config::piezoWallChannel;
	if (int(context->audioInChannels) <= wallChannel) {
		printf("Only one audio input: both piezos are read from it\n");
		wallChannel = baseChannel;
	}
	sensorBuzzRepair.setup();
	if (config::burstRepair) {
		printf("Sensor buzz repair on: the piezos are %.1f ms late\n",
			1000.0f * BurstRepair::delayFrames / sampleRate);
	}
	baseInputFilter.setup(config::inputHighPass, sampleRate);
	wallInputFilter.setup(config::inputHighPass, sampleRate);
	baseHumFilter.setup(config::humHighPass, sampleRate);
	wallHumFilter.setup(config::humHighPass, sampleRate);

	// The ngũ cung notes: the base piezo at Hò's octave, the wall higher.
	float baseNotes[config::noteCount];
	float wallNotes[config::noteCount];
	for (int note = 0; note < config::noteCount; note++) {
		float ratio = powf(2.0f, config::noteCents[note] / 1200.0f);
		baseNotes[note] = config::hoFrequency * ratio;
		wallNotes[note] = config::wallOctave * baseNotes[note];
	}
	baseBank.setup(baseNotes, config::noteCount, sampleRate,
		blocksPerSecond);
	wallBank.setup(wallNotes, config::noteCount, sampleRate,
		blocksPerSecond);
	baseTail.setup(baseNotes, config::noteCount, sampleRate,
		blocksPerSecond);
	wallTail.setup(wallNotes, config::noteCount, sampleRate,
		blocksPerSecond);
	printf("Rain: %s, ringing %.2f s (%.1f s with the pedal)\n",
		RainBank::soundName(), RainBank::normalRingTime(),
		config::heldRingTime);
	hissFilter.setup(config::hissDullCutoff, sampleRate);
	shakerHighPass.setup(config::shakerHighPass, sampleRate);
	shakerLowPass.setup(config::shakerNearCutoff, sampleRate);
	grainCloud.setup(sampleRate);
	catchDrums.setup(sampleRate);
	catchFastEnvelope.setup(0.0005f, 0.02f, sampleRate, 0.0f);
	catchSlowEnvelope.setup(0.03f, 0.3f, sampleRate, 0.0f);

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
	settleControl.setup(0.1f, config::settleTime, blocksPerSecond, 1.0f);
	gripControl.setup(config::gripResponse, config::gripResponse,
		blocksPerSecond, 0.0f);

	int debounceBlocks = int(config::pedalDebounceTime * blocksPerSecond)
		+ 1;
	pedal.setup(debounceBlocks);
	pedalTaps.setup(sampleRate, context->audioFrames,
		debounceBlocks * int(context->audioFrames));
	if (config::looper) {
		looper.setup(sampleRate);
		printf("Loop: tap the pedal to loop the last %d bar(s) at %.0f "
			"bpm (%.2f s)\n", config::loopBars, config::loopTempo,
			looper.loopSeconds(sampleRate));
		if (config::loopOverdub) {
			printf("Overdub: each tap adds a layer; double-tap to "
				"clear\n");
		}
	}
	if (context->digitalFrames > 0) {
		pinMode(context, 0, config::pedalPin, INPUT);
	} else {
		printf("No digital pins: the pedal is off\n");
	}

	gestureTracker.setup(config::imuRate);
	if (config::levelAtStart) {
		printf("Hold the basket flat and still: levelling the motion "
			"sensor for %.1f s\n", config::levelTime);
	}
	if (motionSensor.open(config::imuBus, config::imuAddress)) {
		sensorBus = motionSensor.bus();
		shared.sensorFound = true;
		printf("Motion sensor found on I2C bus %d\n", sensorBus);
	} else {
		printf("No motion sensor found. Playing from the piezos and "
			"pedal only, and retrying every second.\n");
	}
	reconnectCountdown = int(config::imuRate);
	printCountdown = int(config::imuRate / 2.0f);
	framesPerMotionReading = int(sampleRate / config::imuRate);
	motionTask = Bela_createAuxiliaryTask(readMotion, 50, "basket-motion");
	if (motionTask == 0) {
		printf("Could not start the motion task\n");
		return false;
	}

	if (config::recordToFile) {
		if (recorder.setup(sampleRate, context->audioFrames)) {
			printf("Recording take %02d. Press Stop to save it.\n",
				recorder.takeNumber());
		} else {
			printf("Could not open the recording files: not recording\n");
		}
	}
	if (config::logSensors && recorder.isRecording()) {
		if (sensorLog.open(recorder.takeNumber())) {
			printf("Logging the sensors and pedal to %s\n",
				sensorLog.name().c_str());
		} else {
			printf("Could not open the sensor log\n");
		}
	}
	return true;
}

void render(BelaContext* context, void* userData) {
	// ---- Once per block ----
	shared.framesElapsed = context->audioFramesElapsed;
	scheduleMotionReading(context->audioFrames);
	bool pedalHeld = readPedal(context);
	pedalTaps.update(pedalHeld);
	if (pedalTaps.doubleTapped()) {
		looper.clear();
	} else if (pedalTaps.tapped()) {
		looper.tap(pedalTaps.framesSincePress());
	}
	shared.loopPlaying = looper.playing();
	shared.loopLayers = looper.layerCount();
	float grip = readGrip(context);
	updateControls(pedalTaps.holding(), grip);
	checkForThrow();
	catchDrums.updateBlock(context->audioFrames);
	float blockPeak = 0.0f;
	float blockPeakBase = 0.0f;
	float blockPeakWall = 0.0f;

	// ---- Every sample ----
	for (unsigned int frame = 0; frame < context->audioFrames; frame++) {
		float rawBase = audioRead(context, frame, baseChannel);
		float rawWall = audioRead(context, frame, wallChannel);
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
		blockPeak = fmaxf(blockPeak, fabsf(thump));
		blockPeakBase = fmaxf(blockPeakBase, fabsf(rawBase));
		blockPeakWall = fmaxf(blockPeakWall, fabsf(rawWall));

		// Dry rice: the base on the left, the wall on the right.
		float dryLevel = config::dryLevel * block.dryGain;
		float left = dryLevel * (base + config::dryCrossfeed * wall);
		float right = dryLevel * (wall + config::dryCrossfeed * base);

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
		listenForCatch(context->audioFramesElapsed + frame, fast, slow);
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

		// Loop: the bars before your last tap, repeating. Everything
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
		float outputLeft = tanhf(config::masterLevel * left);
		float outputRight = tanhf(config::masterLevel * right);
		audioWrite(context, frame, 0, outputLeft);
		if (context->audioOutChannels > 1) {
			audioWrite(context, frame, 1, outputRight);
		}
		// The take keeps the piezos as they arrived, before the repair,
		// so a replay can redo it (the output is delayFrames later).
		recorder.write(frame, outputLeft, outputRight, rawBase, rawWall);
	}
	recorder.endBlock(context->audioFrames);

	if (blockPeak > shared.inputPeak.load()) {
		shared.inputPeak = blockPeak;
	}
	if (blockPeakBase > shared.logPeakBase.load()) {
		shared.logPeakBase = blockPeakBase;
	}
	if (blockPeakWall > shared.logPeakWall.load()) {
		shared.logPeakWall = blockPeakWall;
	}
}

void cleanup(BelaContext* context, void* userData) {
	// Stop the log first, and let a row being written finish.
	sensorLog.stop();
	usleep(50000);
	motionSensor.close();
	recorder.finish();
	sensorLog.close();
	if (!sensorLog.name().empty()) {
		printf("Saved %s\n", sensorLog.name().c_str());
	}
}
