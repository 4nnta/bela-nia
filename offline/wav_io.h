// wav_io.h
// Minimal WAV reading (the first two channels, 16-bit or 32-bit float)
// and writing (stereo 16-bit), for the offline tests.

#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

struct Audio {
	std::vector<float> left;
	// The second channel; a copy of the left one in a mono file.
	std::vector<float> right;
	float sampleRate = 44100.0f;
};

// One sample of a 16-bit or 32-bit float WAV.
static bool readSample(const unsigned char* sample, int format, int bits,
	float& value);

static uint32_t readUint32(const unsigned char* bytes) {
	return bytes[0] | (bytes[1] << 8) | (bytes[2] << 16)
		| (uint32_t(bytes[3]) << 24);
}

static uint16_t readUint16(const unsigned char* bytes) {
	return uint16_t(bytes[0] | (bytes[1] << 8));
}

// Reads the first two channels of a 16-bit or 32-bit float WAV file.
static bool readWav(const std::string& path, Audio& audio) {
	FILE* file = fopen(path.c_str(), "rb");
	if (!file) {
		return false;
	}
	std::vector<unsigned char> bytes;
	unsigned char buffer[65536];
	size_t count = 0;
	while ((count = fread(buffer, 1, sizeof(buffer), file)) > 0) {
		bytes.insert(bytes.end(), buffer, buffer + count);
	}
	fclose(file);
	if (bytes.size() < 12 || memcmp(bytes.data(), "RIFF", 4) != 0
		|| memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
		return false;
	}
	int format = 0;
	int channels = 0;
	int bits = 0;
	size_t position = 12;
	while (position + 8 <= bytes.size()) {
		const unsigned char* chunk = bytes.data() + position;
		uint32_t size = readUint32(chunk + 4);
		const unsigned char* body = chunk + 8;
		if (memcmp(chunk, "fmt ", 4) == 0) {
			format = readUint16(body);
			channels = readUint16(body + 2);
			audio.sampleRate = float(readUint32(body + 4));
			bits = readUint16(body + 14);
			// WAVE_FORMAT_EXTENSIBLE keeps the real format further on.
			if (format == 0xFFFE) {
				format = readUint16(body + 24);
			}
		} else if (memcmp(chunk, "data", 4) == 0 && channels > 0) {
			size_t bytesPerFrame = size_t(channels) * (bits / 8);
			size_t frames = size / bytesPerFrame;
			size_t bytesPerSample = size_t(bits / 8);
			// A mono file reads its one channel twice.
			size_t rightOffset = 0;
			if (channels > 1) {
				rightOffset = bytesPerSample;
			}
			audio.left.resize(frames);
			audio.right.resize(frames);
			for (size_t frame = 0; frame < frames; frame++) {
				const unsigned char* sample = body + frame * bytesPerFrame;
				if (!readSample(sample, format, bits, audio.left[frame])) {
					return false;
				}
				if (!readSample(sample + rightOffset, format, bits,
					audio.right[frame])) {
					return false;
				}
			}
			return true;
		}
		position += 8 + size + (size & 1);
	}
	return false;
}

static bool readSample(const unsigned char* sample, int format, int bits,
	float& value) {
	if (format == 3 && bits == 32) {
		memcpy(&value, sample, 4);
		return true;
	}
	if (format == 1 && bits == 16) {
		value = int16_t(readUint16(sample)) / 32768.0f;
		return true;
	}
	return false;
}

static void writeBytes(FILE* file, uint32_t value, int count) {
	for (int byte = 0; byte < count; byte++) {
		fputc((value >> (8 * byte)) & 0xFF, file);
	}
}

// Writes a stereo 16-bit WAV file.
static bool writeWav(const std::string& path,
	const std::vector<float>& left, const std::vector<float>& right,
	float sampleRate) {
	FILE* file = fopen(path.c_str(), "wb");
	if (!file) {
		return false;
	}
	uint32_t dataBytes = uint32_t(left.size() * 4);
	fwrite("RIFF", 1, 4, file);
	writeBytes(file, 36 + dataBytes, 4);
	fwrite("WAVEfmt ", 1, 8, file);
	writeBytes(file, 16, 4);
	writeBytes(file, 1, 2);
	writeBytes(file, 2, 2);
	writeBytes(file, uint32_t(sampleRate), 4);
	writeBytes(file, uint32_t(sampleRate) * 4, 4);
	writeBytes(file, 4, 2);
	writeBytes(file, 16, 2);
	fwrite("data", 1, 4, file);
	writeBytes(file, dataBytes, 4);
	for (size_t frame = 0; frame < left.size(); frame++) {
		float pair[2] = {left[frame], right[frame]};
		for (float value : pair) {
			float clamped = fmaxf(-1.0f, fminf(1.0f, value));
			writeBytes(file, uint16_t(int16_t(lrintf(clamped * 32767.0f))),
				2);
		}
	}
	fclose(file);
	return true;
}
