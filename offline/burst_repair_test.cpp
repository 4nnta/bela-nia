// burst_repair_test.cpp
// Runs a take's piezo input through BurstRepair.h, with the sensor
// readings scheduled exactly as render.cpp schedules them (a countdown of
// 441 frames, checked once per 16-frame block), and writes the repaired
// input, moved back by the repair's delay so it lines up with the
// original.
//
// Build:
//   clang++ -std=c++17 -O2 -I../basket \
//       burst_repair_test.cpp -o burst_repair_test
// Run:
//   ./burst_repair_test take-input.wav repaired-input.wav

#include <cstdio>
#include <memory>
#include "BurstRepair.h"
#include "wav_io.h"

int main(int argumentCount, char** arguments) {
	if (argumentCount != 3) {
		printf("Usage: burst_repair_test take-input.wav out.wav\n");
		return 1;
	}
	Audio input;
	if (!readWav(arguments[1], input)) {
		printf("Could not read %s\n", arguments[1]);
		return 1;
	}
	const int framesPerBlock = 16;
	const int framesPerReading = int(input.sampleRate / config::imuRate);
	auto repair = std::make_unique<BurstRepair>();
	repair->setup();

	size_t frames = input.left.size();
	std::vector<float> left(frames, 0.0f);
	std::vector<float> right(frames, 0.0f);
	int countdown = 0;
	int slots = 0;
	for (size_t blockStart = 0; blockStart < frames;
		blockStart += framesPerBlock) {
		countdown -= framesPerBlock;
		if (countdown <= 0) {
			countdown += framesPerReading;
			repair->readingScheduled();
			slots++;
		}
		size_t blockEnd = std::min(blockStart + framesPerBlock, frames);
		for (size_t frame = blockStart; frame < blockEnd; frame++) {
			float base = 0.0f;
			float wall = 0.0f;
			repair->process(input.left[frame], input.right[frame], base,
				wall);
			// Undo the delay so the file lines up with the input.
			long long aligned = (long long)frame - BurstRepair::delayFrames;
			if (aligned >= 0) {
				left[aligned] = base;
				right[aligned] = wall;
			}
		}
	}
	if (!writeWav(arguments[2], left, right, input.sampleRate)) {
		printf("Could not write %s\n", arguments[2]);
		return 1;
	}
	printf("%zu frames, %d slots repaired, delay %d frames\n", frames,
		slots, BurstRepair::delayFrames);
	return 0;
}
