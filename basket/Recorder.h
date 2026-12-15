// Recorder.h
// Records what the instrument plays, and the raw piezos, to WAV files on
// the Bela, so a test can be listened to on a computer. Each run is a new
// numbered take in the project folder, so nothing is overwritten:
//   take-03-output.wav  the stereo output, as you would hear it
//   take-03-input.wav   the two piezos before any processing (base left,
//                       wall right), for trying changes offline later
// Bela's AudioFileWriter streams the audio to disk from its own thread,
// so a take can be as long as you like and render() never waits for it.

#pragma once

#include <atomic>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include <unistd.h>
#include <libraries/AudioFile/AudioFile.h>

class Recorder {
public:
	// Opens the next free take. Returns false if a file can't be opened.
	bool setup(float sampleRate, unsigned int framesPerBlock) {
		rate = sampleRate;
		take = 1;
		while (take < 1000 && fileExists(fileName("output"))) {
			take++;
		}
		outputFile.reset(new AudioFileWriter);
		inputFile.reset(new AudioFileWriter);
		unsigned int wholeRate = (unsigned int)sampleRate;
		bool outputOpened = outputFile->setup(fileName("output"),
			bufferFrames, 2, wholeRate) == 0;
		bool inputOpened = inputFile->setup(fileName("input"),
			bufferFrames, 2, wholeRate) == 0;
		if (!outputOpened || !inputOpened) {
			outputFile.reset();
			inputFile.reset();
			return false;
		}
		outputBlock.assign(2 * framesPerBlock, 0.0f);
		inputBlock.assign(2 * framesPerBlock, 0.0f);
		framesRecorded = 0;
		recording = true;
		return true;
	}

	// Stores one frame of this block. Does nothing when not recording.
	void write(unsigned int frame, float outputLeft, float outputRight,
		float inputBase, float inputWall) {
		if (!recording) {
			return;
		}
		outputBlock[2 * frame] = outputLeft;
		outputBlock[2 * frame + 1] = outputRight;
		inputBlock[2 * frame] = inputBase;
		inputBlock[2 * frame + 1] = inputWall;
	}

	// Hands the block to the disk writers. Call once at the end of render().
	void endBlock(unsigned int frames) {
		if (!recording) {
			return;
		}
		outputFile->setSamples(outputBlock.data(), 2 * frames);
		inputFile->setSamples(inputBlock.data(), 2 * frames);
		framesRecorded += frames;
	}

	bool isRecording() const {
		return recording;
	}

	int takeNumber() const {
		return take;
	}

	float secondsRecorded() const {
		return float(framesRecorded.load()) / rate;
	}

	// Writes the end of the take and closes both files. Call it from
	// cleanup(), after the audio has stopped.
	void finish() {
		if (!recording) {
			return;
		}
		recording = false;
		// The disk thread checks for a full buffer every 0.1 s. Let it
		// write any buffer still waiting before handing it another.
		usleep(diskWaitMicroseconds);
		// The writers only save whole buffers, so pad the last one with
		// silence. This adds up to 0.4 s of silence at the end of the take.
		std::vector<float> silence(2 * bufferFrames, 0.0f);
		outputFile->setSamples(silence.data(), silence.size());
		inputFile->setSamples(silence.data(), silence.size());
		usleep(diskWaitMicroseconds);
		// Closing the writers waits for their disk thread to finish.
		outputFile.reset();
		inputFile.reset();
		printf("Saved take %02d: %.1f s\n", take, secondsRecorded());
	}

private:
	std::string fileName(const char* kind) const {
		char name[64];
		snprintf(name, sizeof(name), "take-%02d-%s.wav", take, kind);
		return name;
	}

	static bool fileExists(const std::string& name) {
		return access(name.c_str(), F_OK) == 0;
	}

	// Frames per disk buffer: about 0.37 s, well over the disk thread's
	// 0.1 s check, so no buffer is missed.
	static constexpr unsigned int bufferFrames = 16384;
	static constexpr unsigned int diskWaitMicroseconds = 300000;

	std::unique_ptr<AudioFileWriter> outputFile;
	std::unique_ptr<AudioFileWriter> inputFile;
	std::vector<float> outputBlock;
	std::vector<float> inputBlock;
	std::atomic<unsigned int> framesRecorded{0};
	float rate = 44100.0f;
	int take = 1;
	std::atomic<bool> recording{false};
};
