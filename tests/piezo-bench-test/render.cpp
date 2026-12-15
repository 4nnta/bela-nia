// Piezo bench test: hear and see the two piezos.
// Piezo A goes to LINE IN left, piezo B to LINE IN right.
// Open the scope in the Bela IDE to watch both signals.
// The console prints the loudest value from each side
// twice a second.

#include <Bela.h>
#include <libraries/Scope/Scope.h>
#include <cmath>

// How much louder the piezos are in your headphones.
const float headphoneGain = 4.0f;

// How often the console prints the peak levels, in seconds.
const float printEverySeconds = 0.5f;

Scope scope;
float peakLeft = 0.0f;
float peakRight = 0.0f;
int framesPerPrint = 0;
int framesUntilPrint = 0;

bool setup(BelaContext* context, void* userData) {
	if (context->audioInChannels < 2) {
		printf("This test needs two audio inputs\n");
		return false;
	}
	scope.setup(2, context->audioSampleRate);
	framesPerPrint = int(context->audioSampleRate * printEverySeconds);
	framesUntilPrint = framesPerPrint;
	return true;
}

void render(BelaContext* context, void* userData) {
	for (unsigned int frame = 0; frame < context->audioFrames; frame++) {
		float left = audioRead(context, frame, 0);
		float right = audioRead(context, frame, 1);
		scope.log(left, right);

		// Remember the loudest sample since the last print.
		peakLeft = fmaxf(peakLeft, fabsf(left));
		peakRight = fmaxf(peakRight, fabsf(right));

		// tanh rounds off hard taps so they can't blast your ears.
		audioWrite(context, frame, 0, tanhf(left * headphoneGain));
		audioWrite(context, frame, 1, tanhf(right * headphoneGain));
	}

	framesUntilPrint -= int(context->audioFrames);
	if (framesUntilPrint <= 0) {
		rt_printf("peak   A (left) %.3f   B (right) %.3f\n",
			peakLeft, peakRight);
		peakLeft = 0.0f;
		peakRight = 0.0f;
		framesUntilPrint = framesPerPrint;
	}
}

void cleanup(BelaContext* context, void* userData) {
}
