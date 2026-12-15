// MotionSensor.h
// Reads the MPU-6050 motion sensor (on the GY-521 board) over I2C, using
// Linux's i2c-dev driver. Only call it from setup() or the motion task,
// never from render(): an I2C read takes about half a millisecond.

#pragma once

#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <linux/i2c-dev.h>

// One reading: acceleration in g and rotation in degrees per second, on
// the sensor's own X, Y and Z axes.
struct MotionSample {
	float accelX = 0.0f;
	float accelY = 0.0f;
	float accelZ = 1.0f;
	float gyroX = 0.0f;
	float gyroY = 0.0f;
	float gyroZ = 0.0f;
};

class MotionSensor {
public:
	// Opens the sensor and sets it up. bus = -1 tries buses 0 to 5.
	// Returns true if a sensor answered.
	bool open(int bus, int address) {
		if (bus >= 0) {
			return openBus(bus, address);
		}
		for (int candidate = 0; candidate <= 5; candidate++) {
			if (openBus(candidate, address)) {
				return true;
			}
		}
		return false;
	}

	bool read(MotionSample& sample) {
		uint8_t raw[14];
		if (!readRegisters(registerAccelXHigh, raw, 14)) {
			return false;
		}
		// Seven big-endian 16-bit values: accel X Y Z, temperature,
		// gyro X Y Z.
		sample.accelX = combine(raw[0], raw[1]) / accelPerG;
		sample.accelY = combine(raw[2], raw[3]) / accelPerG;
		sample.accelZ = combine(raw[4], raw[5]) / accelPerG;
		sample.gyroX = combine(raw[8], raw[9]) / gyroPerDegree;
		sample.gyroY = combine(raw[10], raw[11]) / gyroPerDegree;
		sample.gyroZ = combine(raw[12], raw[13]) / gyroPerDegree;
		return true;
	}

	void close() {
		if (fileDescriptor >= 0) {
			::close(fileDescriptor);
		}
		fileDescriptor = -1;
	}

	bool isOpen() const {
		return fileDescriptor >= 0;
	}

	// The bus the sensor was found on, or -1.
	int bus() const {
		return busNumber;
	}

private:
	// MPU-6050 registers.
	static constexpr uint8_t registerSampleRateDivider = 0x19;
	static constexpr uint8_t registerConfig = 0x1A;
	static constexpr uint8_t registerGyroConfig = 0x1B;
	static constexpr uint8_t registerAccelConfig = 0x1C;
	static constexpr uint8_t registerAccelXHigh = 0x3B;
	static constexpr uint8_t registerPowerManagement = 0x6B;
	static constexpr uint8_t registerWhoAmI = 0x75;

	// Ranges set below: accelerometer +-8 g, gyro +-500 degrees/s.
	static constexpr float accelPerG = 4096.0f;
	static constexpr float gyroPerDegree = 65.5f;

	bool openBus(int bus, int address) {
		char path[32];
		snprintf(path, sizeof(path), "/dev/i2c-%d", bus);
		int descriptor = ::open(path, O_RDWR);
		if (descriptor < 0) {
			return false;
		}
		// Fails if a kernel driver already owns this address on the bus.
		if (ioctl(descriptor, I2C_SLAVE, address) < 0) {
			::close(descriptor);
			return false;
		}
		fileDescriptor = descriptor;
		uint8_t identity = 0;
		bool answered = readRegisters(registerWhoAmI, &identity, 1);
		if (!answered || !isMotionSensor(identity)) {
			close();
			return false;
		}
		if (!configure()) {
			printf("Motion sensor on bus %d did not accept its settings\n",
				bus);
			close();
			return false;
		}
		busNumber = bus;
		return true;
	}

	// 0x68 is the MPU-6050. Some GY-521 boards carry a compatible chip
	// that answers 0x70, 0x71, 0x72, 0x73 or 0x98.
	static bool isMotionSensor(uint8_t identity) {
		const uint8_t known[] = {0x68, 0x70, 0x71, 0x72, 0x73, 0x98};
		for (uint8_t value : known) {
			if (identity == value) {
				return true;
			}
		}
		return false;
	}

	bool configure() {
		// Wake up, clocked from the X gyro (steadier than the default).
		if (!writeRegister(registerPowerManagement, 0x01)) {
			return false;
		}
		usleep(100000);
		// Low-pass filter at about 44 Hz, so the output rate is 1 kHz.
		bool configured = writeRegister(registerConfig, 0x03);
		// 1 kHz / (1 + 9) = 100 readings per second.
		configured = configured
			&& writeRegister(registerSampleRateDivider, 9);
		// Gyro +-500 degrees per second.
		configured = configured && writeRegister(registerGyroConfig, 0x08);
		// Accelerometer +-8 g, room for the catch's spike.
		configured = configured
			&& writeRegister(registerAccelConfig, 0x10);
		return configured;
	}

	bool writeRegister(uint8_t reg, uint8_t value) {
		uint8_t data[2] = {reg, value};
		return ::write(fileDescriptor, data, 2) == 2;
	}

	bool readRegisters(uint8_t reg, uint8_t* data, int count) {
		if (::write(fileDescriptor, &reg, 1) != 1) {
			return false;
		}
		return ::read(fileDescriptor, data, count) == count;
	}

	static float combine(uint8_t high, uint8_t low) {
		int16_t value = int16_t((uint16_t(high) << 8) | uint16_t(low));
		return float(value);
	}

	int fileDescriptor = -1;
	int busNumber = -1;
};
