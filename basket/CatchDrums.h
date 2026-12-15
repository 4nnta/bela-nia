// CatchDrums.h
// A kick or a snare made from the catch's own thump, with nothing
// synthesised. When a catch is heard, the next few tens of milliseconds
// of piezo sound are let through and rung through low resonators:
//   kick   one resonator whose note falls, like a drum head;
//   snare  two higher body notes, plus the rice settling after the catch
//          as the snare's rattle.

#pragma once

#include <cmath>
#include "DspTools.h"
#include "Resonator.h"
#include "Settings.h"

class CatchDrums {
public:
	void setup(float sampleRate) {
		rate = sampleRate;
		kickBody.setup(config::kickEndFrequency, config::kickRingTime,
			rate, ResonatorGain::Peak);
		snareLow.setup(config::snareLowFrequency, config::snareRingTime,
			rate, ResonatorGain::Peak);
		snareHigh.setup(config::snareHighFrequency, config::snareRingTime,
			rate, ResonatorGain::Peak);
		kickInputFilter.setup(config::kickInputCutoff, rate);
		rattleFilter.setup(config::rattleHighPass, rate);
		gateDecay = expf(-1.0f / (config::thumpGateTime * rate));
		rattleDecay = expf(-1.0f / (config::snareRattleTime * rate));
	}

	// Starts a hit. size is 0 to 1; thumpLevel is how loud the catch was,
	// so every catch drives the drums equally hard whatever its volume.
	void trigger(bool snare, float size, float thumpLevel) {
		isSnare = snare;
		hitSize = size;
		inputScale = 1.0f / fmaxf(thumpLevel, 0.001f);
		gate = 1.0f;
		rattle = 0.0f;
		if (snare) {
			rattle = 1.0f;
		} else {
			kickFrequency = config::kickStartFrequency;
			kickSweeping = true;
		}
	}

	// Call once per block: the kick's note falls toward its resting note.
	void updateBlock(int frames) {
		if (!kickSweeping) {
			return;
		}
		float fall = expf(-float(frames) / (config::kickSweepTime * rate));
		float distance = kickFrequency - config::kickEndFrequency;
		kickFrequency = config::kickEndFrequency + distance * fall;
		kickBody.setFrequency(kickFrequency);
		if (distance < 0.5f) {
			kickSweeping = false;
		}
	}

	// thump is the piezo sound. Returns the drum sound.
	float process(float thump) {
		float excitation = gate * inputScale * thump;
		gate *= gateDecay;
		float kickInput = 0.0f;
		float snareInput = 0.0f;
		if (isSnare) {
			snareInput = excitation;
		} else {
			kickInput = excitation;
		}
		float kick = kickBody.process(kickInputFilter.process(kickInput));
		float snareBody = snareLow.process(snareInput)
			+ snareHigh.process(snareInput);
		float rattleSound = rattle * inputScale
			* rattleFilter.process(thump);
		rattle *= rattleDecay;
		float drive = config::drumDrive * (kick + snareBody)
			+ config::rattleLevel * rattleSound;
		return hitSize * tanhf(drive);
	}

private:
	float rate = 44100.0f;
	Resonator kickBody;
	Resonator snareLow;
	Resonator snareHigh;
	LowPass kickInputFilter;
	HighPass rattleFilter;
	float gateDecay = 0.0f;
	float rattleDecay = 0.0f;
	bool isSnare = false;
	float hitSize = 0.0f;
	float inputScale = 1.0f;
	float gate = 0.0f;
	float rattle = 0.0f;
	float kickFrequency = 48.0f;
	bool kickSweeping = false;
};
