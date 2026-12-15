// SensorLog.h
// Logs what the motion sensor and the pedal did during a take, one row
// per motion reading (100 a second), to take-NN-sensors.csv beside the
// take's WAV files. The time column counts audio frames, so a row lines
// up with the same moment in take-NN-input.wav and take-NN-output.wav.
// Only the motion task writes rows; cleanup() closes the file.

#pragma once

#include <atomic>
#include <cstdio>
#include <string>
#include "Gestures.h"

// What the audio thread saw since the last row.
struct AudioSnapshot {
	float seconds = 0.0f;
	bool pedalHeld = false;
	// The loudest raw piezo samples (1.0 = clipping).
	float peakBase = 0.0f;
	float peakWall = 0.0f;
	// A catch was heard after a toss, with its air time.
	bool caught = false;
	float airTime = 0.0f;
};

class SensorLog {
public:
	bool open(int take) {
		char name[64];
		snprintf(name, sizeof(name), "take-%02d-sensors.csv", take);
		fileName = name;
		file = fopen(name, "w");
		if (file == nullptr) {
			return false;
		}
		// A large buffer, so the disk is written a few times a minute.
		setvbuf(file, nullptr, _IOFBF, 1 << 16);
		fprintf(file, "time_s,pedal,peak_base,peak_wall,caught,"
			"air_time_s,sensor,levelling,accel_x_g,accel_y_g,accel_z_g,"
			"gyro_x_dps,gyro_y_dps,gyro_z_dps,gravity_x,gravity_y,"
			"gravity_z,tilt_deg,lean_deg,note,motion,roundness,swirl,"
			"shake,pan,distance,still,thrown\n");
		writing = true;
		return true;
	}

	const std::string& name() const {
		return fileName;
	}

	// One row. hasReading is false while no sensor answers: the sensor
	// columns are then left empty.
	void write(const AudioSnapshot& audio, bool hasReading,
		const GestureReading& reading) {
		if (!writing) {
			return;
		}
		fprintf(file, "%.4f,%d,%.4f,%.4f,%d,%.3f,", audio.seconds,
			int(audio.pedalHeld), audio.peakBase, audio.peakWall,
			int(audio.caught), audio.airTime);
		if (!hasReading) {
			fprintf(file, "0,,,,,,,,,,,,,,,,,,,,,\n");
			return;
		}
		const MotionSample& motion = reading.levelled;
		fprintf(file, "1,%d,%.4f,%.4f,%.4f,%.2f,%.2f,%.2f,"
			"%.4f,%.4f,%.4f,%.2f,%.1f,%d,%.3f,%.3f,%.3f,%.3f,"
			"%.3f,%.3f,%d,%d\n",
			int(reading.levelling), motion.accelX, motion.accelY,
			motion.accelZ, motion.gyroX, motion.gyroY, motion.gyroZ,
			reading.gravityX, reading.gravityY, reading.gravityZ,
			reading.tiltAngle, reading.rawLeanAngle, reading.leadNote,
			reading.motion, reading.roundness, reading.swirl,
			reading.shake, reading.pan, reading.distance,
			int(reading.still), int(reading.thrown));
	}

	// Stops new rows. Call before close(), and give the motion task a
	// moment to finish a row it may be writing.
	void stop() {
		writing = false;
	}

	void close() {
		if (file != nullptr) {
			fclose(file);
			file = nullptr;
		}
	}

private:
	FILE* file = nullptr;
	std::string fileName;
	std::atomic<bool> writing{false};
};
