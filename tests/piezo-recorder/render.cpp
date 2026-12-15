// Piezo recorder: records both line inputs to a WAV file on the Bela,
// so you can listen on your computer when you have no headphones.
// Piezo A goes to LINE IN left, piezo B to LINE IN right.
// Press Run, play the piezos, then press Stop. The recording is saved
// as piezo-recording.wav in this project's folder.
// It also plays the piezos to the headphone socket, like the bench test.

#include <Bela.h>
#include <libraries/AudioFile/AudioFile.h>
#include <libraries/Scope/Scope.h>
#include <cmath>
#include <string>
#include <vector>

// The longest recording kept, in seconds. Recording stops after this.
const float maxRecordSeconds = 60.0f;

// The file the recording is saved to, in this project's folder.
const std::string recordingFileName = "piezo-recording.wav";

// How much louder the piezos are in your headphones.
const float headphoneGain = 4.0f;

// How often the console prints the status, in seconds.
const float printEverySeconds = 1.0f;

Scope scope;
std::vector<std::vector<float>> recording;
unsigned int sampleRate = 0;
unsigned int maxRecordFrames = 0;
unsigned int framesRecorded = 0;
float peakLeft = 0.0f;
float peakRight = 0.0f;
int framesPerPrint = 0;
int framesUntilPrint = 0;

bool setup(BelaContext* context, void* userData) {
	if (context->audioInChannels < 2) {
		printf("This recorder needs two audio inputs\n");
		return false;
	}
	sampleRate = (unsigned int)context->audioSampleRate;
	maxRecordFrames = (unsigned int)(maxRecordSeconds * sampleRate);

	// Reserve the whole recording now: render() must not allocate memory.
	recording.assign(2, std::vector<float>(maxRecordFrames, 0.0f));

	scope.setup(2, context->audioSampleRate);
	framesPerPrint = int(context->audioSampleRate * printEverySeconds);
	framesUntilPrint = framesPerPrint;
	printf("Recording up to %.0f s. Press Stop to save.\n",
		maxRecordSeconds);
	return true;
}

void render(BelaContext* context, void* userData) {
	for (unsigned int frame = 0; frame < context->audioFrames; frame++) {
		float left = audioRead(context, frame, 0);
		float right = audioRead(context, frame, 1);
		scope.log(left, right);

		// Keep the raw input, before any headphone gain.
		if (framesRecorded < maxRecordFrames) {
			recording[0][framesRecorded] = left;
			recording[1][framesRecorded] = right;
			framesRecorded++;
		}

		// Remember the loudest sample since the last print.
		peakLeft = fmaxf(peakLeft, fabsf(left));
		peakRight = fmaxf(peakRight, fabsf(right));

		// tanh rounds off hard taps so they can't blast your ears.
		audioWrite(context, frame, 0, tanhf(left * headphoneGain));
		audioWrite(context, frame, 1, tanhf(right * headphoneGain));
	}

	framesUntilPrint -= int(context->audioFrames);
	if (framesUntilPrint <= 0) {
		float secondsRecorded = float(framesRecorded) / sampleRate;
		bool recordingFull = framesRecorded >= maxRecordFrames;
		rt_printf("recorded %4.1f s   peak A %.3f   B %.3f%s\n",
			secondsRecorded, peakLeft, peakRight,
			recordingFull ? "   full: press Stop" : "");
		peakLeft = 0.0f;
		peakRight = 0.0f;
		framesUntilPrint = framesPerPrint;
	}
}

void cleanup(BelaContext* context, void* userData) {
	// Save only the part that was actually recorded.
	for (std::vector<float>& channel : recording) {
		channel.resize(framesRecorded);
	}
	int framesWritten = AudioFileUtilities::write(recordingFileName,
		recording, sampleRate);
	if (framesWritten > 0) {
		printf("Saved %.1f s to %s\n",
			float(framesWritten) / sampleRate, recordingFileName.c_str());
	} else {
		printf("Could not save %s\n", recordingFileName.c_str());
	}
}
