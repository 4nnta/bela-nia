// Gestures.h
// Works out what the basket is doing from the motion sensor, about 100
// times a second:
//   swirl vs shake  the shape of the sideways motion over ~0.6 s: a
//                   circle is a swirl, a line is a shake (and its angle
//                   says left-right or front-back);
//   tilt            which way gravity leans: flat or 12h, 3h, 6h, 9h;
//   holding still   almost no motion for about a second;
//   throw           the upward push that starts a toss. The catch itself
//                   is heard by the piezos, in render.cpp.
// With levelAtStart, the first half second of readings finds which way
// is up, and every reading after it is turned so that Z points up.

#pragma once

#include <cmath>
#include "DspTools.h"
#include "MotionSensor.h"
#include "Settings.h"

// What the basket is doing, from one sensor reading.
struct GestureReading {
	// How hard the basket moves sideways, 0 to 1.
	float motion = 0.0f;
	// Shape of the sideways motion: 0 = a line (shake), 1 = a circle.
	float roundness = 0.0f;
	// Levels of the swirl and shake voices, 0 to 1. They crossfade.
	float swirl = 0.0f;
	float shake = 0.0f;
	// How much the shake runs left-right (9h-3h) or front-back (12h-6h).
	float leftRight = 0.0f;
	float frontBack = 0.0f;
	// Where the basket is within a shake: pan -1 = 9h, +1 = 3h; distance
	// -1 = toward you (6h), +1 = away from you (12h).
	float pan = 0.0f;
	float distance = 0.0f;
	// The tilt's lead note: 0 = flat (Hò), 1 = 12h, 2 = 3h, 3 = 6h, 4 = 9h.
	int leadNote = 0;
	// True after about a second of holding still.
	bool still = false;
	// True on the reading where an upward throw starts a toss.
	bool thrown = false;
	// True while the first readings are used to find which way is up;
	// the other values stay at rest until it is done.
	bool levelling = false;
	// True on the reading where levelling finishes.
	bool justLevelled = false;
	// For the console printout and the sensor log.
	float tiltAngle = 0.0f;
	float rawLeanAngle = 0.0f;
	float axisAngle = 0.0f;
	float gravityX = 0.0f;
	float gravityY = 0.0f;
	float gravityZ = 1.0f;
	// The reading turned so that Z points up.
	MotionSample levelled;
};

class GestureTracker {
public:
	void setup(float readingsPerSecond) {
		rate = readingsPerSecond;
		gravityCoefficient = smoothingCoefficient(config::gravitySmoothing,
			rate);
		historyLength = int(config::gestureWindow * rate);
		if (historyLength < 4) {
			historyLength = 4;
		}
		if (historyLength > maxHistory) {
			historyLength = maxHistory;
		}
		// Unit vectors, in the sensor's X-Y plane, pointing to 12h and 3h.
		float twelve = config::twelveOClockAngle * pi / 180.0f;
		float three = (config::twelveOClockAngle - 90.0f) * pi / 180.0f;
		twelveX = cosf(twelve);
		twelveY = sinf(twelve);
		threeX = cosf(three);
		threeY = sinf(three);
		stillReadingsNeeded = int(config::stillTime * rate);
		throwCooldownReadings = int(config::throwCooldown * rate);
		levelReadingsLeft = 0;
		if (config::levelAtStart) {
			levelReadingsLeft = int(config::levelTime * rate);
			if (levelReadingsLeft < 1) {
				levelReadingsLeft = 1;
			}
		}
	}

	// Which way was up, in the sensor's own axes, when it was levelled.
	float upX() const { return measuredUpX; }
	float upY() const { return measuredUpY; }
	float upZ() const { return measuredUpZ; }
	// The size of gravity while levelling, in g: about 1 if it was still.
	float levelGravity() const { return measuredGravity; }

	GestureReading update(const MotionSample& rawSample) {
		GestureReading reading;
		if (levelReadingsLeft > 0) {
			levelSumX += rawSample.accelX;
			levelSumY += rawSample.accelY;
			levelSumZ += rawSample.accelZ;
			levelSumCount++;
			levelReadingsLeft--;
			reading.levelling = true;
			reading.levelled = rawSample;
			if (levelReadingsLeft == 0) {
				computeLevel();
				reading.justLevelled = true;
			}
			return reading;
		}
		MotionSample sample = orient(rawSample);
		reading.levelled = sample;

		// Gravity is the reading smoothed slowly; the rest is movement.
		if (firstReading) {
			gravityX = sample.accelX;
			gravityY = sample.accelY;
			gravityZ = sample.accelZ;
			firstReading = false;
		}
		gravityX += gravityCoefficient * (sample.accelX - gravityX);
		gravityY += gravityCoefficient * (sample.accelY - gravityY);
		gravityZ += gravityCoefficient * (sample.accelZ - gravityZ);
		float moveX = sample.accelX - gravityX;
		float moveY = sample.accelY - gravityY;

		trackSideways(moveX, moveY, reading);
		trackTilt(reading);
		trackStillness(sample, reading);
		trackThrow(sample, reading);
		reading.gravityX = gravityX;
		reading.gravityY = gravityY;
		reading.gravityZ = gravityZ;
		return reading;
	}

private:
	static constexpr int maxHistory = 256;

	// Turns the reading into a frame with Z pointing up.
	MotionSample orient(const MotionSample& rawSample) const {
		MotionSample sample = rawSample;
		if (config::levelAtStart) {
			rotate(rawSample.accelX, rawSample.accelY, rawSample.accelZ,
				sample.accelX, sample.accelY, sample.accelZ);
			rotate(rawSample.gyroX, rawSample.gyroY, rawSample.gyroZ,
				sample.gyroX, sample.gyroY, sample.gyroZ);
			return sample;
		}
		if (config::imuUpsideDown) {
			// Upside down is a half turn about X: Y and Z flip.
			sample.accelY = -sample.accelY;
			sample.accelZ = -sample.accelZ;
			sample.gyroY = -sample.gyroY;
			sample.gyroZ = -sample.gyroZ;
		}
		return sample;
	}

	// The rotation that turns the measured "up" onto Z by the shortest
	// way (Rodrigues' formula). At rest the accelerometer reads +1 g
	// along whichever axis points up.
	void computeLevel() {
		float count = float(levelSumCount);
		float x = levelSumX / count;
		float y = levelSumY / count;
		float z = levelSumZ / count;
		measuredGravity = sqrtf(x * x + y * y + z * z);
		if (measuredGravity < 0.1f) {
			// No usable reading: keep the sensor's own axes.
			measuredUpX = 0.0f;
			measuredUpY = 0.0f;
			measuredUpZ = 1.0f;
			return;
		}
		measuredUpX = x / measuredGravity;
		measuredUpY = y / measuredGravity;
		measuredUpZ = z / measuredGravity;
		float upX = measuredUpX;
		float upY = measuredUpY;
		float cosine = measuredUpZ;
		if (cosine < -0.999f) {
			// Upside down: a half turn about X.
			rotation[0][0] = 1.0f; rotation[0][1] = 0.0f; rotation[0][2] = 0.0f;
			rotation[1][0] = 0.0f; rotation[1][1] = -1.0f; rotation[1][2] = 0.0f;
			rotation[2][0] = 0.0f; rotation[2][1] = 0.0f; rotation[2][2] = -1.0f;
			return;
		}
		float share = 1.0f / (1.0f + cosine);
		rotation[0][0] = 1.0f - upX * upX * share;
		rotation[0][1] = -upX * upY * share;
		rotation[0][2] = -upX;
		rotation[1][0] = -upX * upY * share;
		rotation[1][1] = 1.0f - upY * upY * share;
		rotation[1][2] = -upY;
		rotation[2][0] = upX;
		rotation[2][1] = upY;
		rotation[2][2] = cosine;
	}

	void rotate(float x, float y, float z, float& outX, float& outY,
		float& outZ) const {
		outX = rotation[0][0] * x + rotation[0][1] * y + rotation[0][2] * z;
		outY = rotation[1][0] * x + rotation[1][1] * y + rotation[1][2] * z;
		outZ = rotation[2][0] * x + rotation[2][1] * y + rotation[2][2] * z;
	}

	// A sensor angle (counter-clockwise from X, seen from above) as a
	// clock angle (clockwise from 12h): 0 = 12h, 90 = 3h, 180 = 6h.
	static float toClockAngle(float sensorAngle) {
		return wrapDegrees(config::twelveOClockAngle - sensorAngle);
	}

	// Swirl vs shake, the shake's direction, and where the basket is.
	void trackSideways(float moveX, float moveY, GestureReading& reading) {
		historyX[historyIndex] = moveX;
		historyY[historyIndex] = moveY;
		historyIndex++;
		if (historyIndex >= historyLength) {
			historyIndex = 0;
		}
		if (historyCount < historyLength) {
			historyCount++;
		}

		// The spread of the recent sideways motion: its covariance.
		float spreadXX = 0.0f;
		float spreadYY = 0.0f;
		float spreadXY = 0.0f;
		for (int index = 0; index < historyCount; index++) {
			spreadXX += historyX[index] * historyX[index];
			spreadYY += historyY[index] * historyY[index];
			spreadXY += historyX[index] * historyY[index];
		}
		spreadXX /= float(historyCount);
		spreadYY /= float(historyCount);
		spreadXY /= float(historyCount);

		// Its two eigenvalues: the spread along the main axis and across
		// it. A line has nothing across; a circle has both equal.
		float total = spreadXX + spreadYY;
		float difference = spreadXX - spreadYY;
		float offset = sqrtf(0.25f * difference * difference
			+ spreadXY * spreadXY);
		float along = 0.5f * total + offset;
		float across = fmaxf(0.5f * total - offset, 0.0f);

		float size = sqrtf(total);
		float motionRange = config::motionFull - config::motionFloor;
		reading.motion = clampValue((size - config::motionFloor)
			/ motionRange, 0.0f, 1.0f);
		if (along > 1.0e-6f) {
			reading.roundness = across / along;
		}
		float swirlShare = smoothStep(config::circleStart,
			config::circleFull, reading.roundness);
		reading.swirl = reading.motion * swirlShare;
		reading.shake = reading.motion * (1.0f - swirlShare);

		// The main axis, as a clock angle, and how much of it runs
		// front-back (12h-6h) or left-right (9h-3h).
		float sensorAxis = 0.5f * atan2f(2.0f * spreadXY, difference)
			* 180.0f / pi;
		float clockAxis = toClockAngle(sensorAxis);
		reading.axisAngle = fmodf(clockAxis, 180.0f);
		float axisRadians = clockAxis * pi / 180.0f;
		reading.frontBack = cosf(axisRadians) * cosf(axisRadians);
		reading.leftRight = sinf(axisRadians) * sinf(axisRadians);

		// In a back-and-forth shake the basket is furthest out when the
		// push is strongest the other way, so position ~ -acceleration.
		float scale = 1.4f * sqrtf(along) + 0.001f;
		float towardThree = moveX * threeX + moveY * threeY;
		float towardTwelve = moveX * twelveX + moveY * twelveY;
		reading.pan = clampValue(-towardThree / scale, -1.0f, 1.0f);
		reading.distance = clampValue(-towardTwelve / scale, -1.0f, 1.0f);
	}

	// Tilt picks the lead note, with hysteresis and a hold time.
	void trackTilt(GestureReading& reading) {
		float sideways = sqrtf(gravityX * gravityX + gravityY * gravityY);
		reading.tiltAngle = atan2f(sideways, gravityZ) * 180.0f / pi;
		// The side that dips is opposite to where the sensor feels
		// gravity's reaction, hence the minus signs.
		float leanRadians = atan2f(-gravityY, -gravityX);
		reading.rawLeanAngle = wrapDegrees(leanRadians * 180.0f / pi);
		float clockLean = toClockAngle(reading.rawLeanAngle);

		int wanted = currentNote;
		if (currentNote == 0) {
			if (reading.tiltAngle > config::tiltOn) {
				wanted = noteForClockAngle(clockLean);
			}
		} else if (reading.tiltAngle < config::tiltOff) {
			wanted = 0;
		} else {
			// Stay on the current direction until the lean is well
			// past the halfway line to the next one (45 + 10 degrees).
			float centre = float(currentNote - 1) * 90.0f;
			if (angleBetween(clockLean, centre) > 55.0f) {
				wanted = noteForClockAngle(clockLean);
			}
		}

		if (wanted == currentNote) {
			candidateNote = currentNote;
			candidateReadings = 0;
		} else {
			if (wanted != candidateNote) {
				candidateNote = wanted;
				candidateReadings = 0;
			}
			candidateReadings++;
			float holdTime = config::tiltHoldMoving;
			if (reading.motion < config::calmMotion) {
				holdTime = config::tiltHoldCalm;
			}
			if (candidateReadings >= int(holdTime * rate)) {
				currentNote = candidateNote;
				candidateReadings = 0;
			}
		}
		reading.leadNote = currentNote;
	}

	// 12h -> 1, 3h -> 2, 6h -> 3, 9h -> 4.
	static int noteForClockAngle(float clockAngle) {
		int quarter = int(floorf(wrapDegrees(clockAngle + 45.0f) / 90.0f));
		return (quarter % 4) + 1;
	}

	void trackStillness(const MotionSample& sample, GestureReading& reading) {
		float rotation = sqrtf(sample.gyroX * sample.gyroX
			+ sample.gyroY * sample.gyroY + sample.gyroZ * sample.gyroZ);
		bool calm = reading.motion < config::stillMotion
			&& rotation < config::stillRotation;
		if (calm) {
			stillReadings++;
		} else {
			stillReadings = 0;
		}
		reading.still = stillReadings >= stillReadingsNeeded;
	}

	// A throw is an upward push, along gravity, stronger than throwForce
	// and stronger than any sideways push at the same moment.
	void trackThrow(const MotionSample& sample, GestureReading& reading) {
		if (throwCooldownLeft > 0) {
			throwCooldownLeft--;
			return;
		}
		float gravitySize = sqrtf(gravityX * gravityX
			+ gravityY * gravityY + gravityZ * gravityZ);
		if (gravitySize < 0.1f) {
			return;
		}
		float alongGravity = (sample.accelX * gravityX
			+ sample.accelY * gravityY + sample.accelZ * gravityZ)
			/ gravitySize;
		float upward = alongGravity - gravitySize;
		float totalSquared = sample.accelX * sample.accelX
			+ sample.accelY * sample.accelY + sample.accelZ * sample.accelZ;
		float sidewaysNow = sqrtf(fmaxf(totalSquared
			- alongGravity * alongGravity, 0.0f));
		bool strongEnough = upward > config::throwForce;
		bool mostlyUpward = upward > config::throwDominance * sidewaysNow;
		if (strongEnough && mostlyUpward) {
			reading.thrown = true;
			throwCooldownLeft = throwCooldownReadings;
		}
	}

	float rate = 100.0f;
	float gravityCoefficient = 0.01f;
	bool firstReading = true;
	float gravityX = 0.0f;
	float gravityY = 0.0f;
	float gravityZ = 1.0f;

	float historyX[maxHistory] = {};
	float historyY[maxHistory] = {};
	int historyLength = 60;
	int historyIndex = 0;
	int historyCount = 0;

	float twelveX = 1.0f;
	float twelveY = 0.0f;
	float threeX = 0.0f;
	float threeY = -1.0f;

	int currentNote = 0;
	int candidateNote = 0;
	int candidateReadings = 0;

	int stillReadings = 0;
	int stillReadingsNeeded = 100;

	int throwCooldownLeft = 0;
	int throwCooldownReadings = 35;

	// Levelling: the readings summed so far, and the result.
	int levelReadingsLeft = 0;
	int levelSumCount = 0;
	float levelSumX = 0.0f;
	float levelSumY = 0.0f;
	float levelSumZ = 0.0f;
	float measuredUpX = 0.0f;
	float measuredUpY = 0.0f;
	float measuredUpZ = 1.0f;
	float measuredGravity = 1.0f;
	float rotation[3][3] = {
		{1.0f, 0.0f, 0.0f},
		{0.0f, 1.0f, 0.0f},
		{0.0f, 0.0f, 1.0f}
	};
};
