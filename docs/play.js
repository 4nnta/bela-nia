// play.js: a virtual Nia to play in the browser.
//
// The gestures follow the real instrument (Settings.h, Gestures.h,
// Looper.h): lean to pick one of five notes, swirl for the rain, shake for
// bursts of grain, toss for a drum, and the pedal to loop the last bar.
// Every sound is a real recording of Nia (clips.js), not a synth.
(function () {
	"use strict";

	const canvas = document.getElementById("nia-canvas");
	const clips = window.NIA_CLIPS;
	if (!canvas || !clips) {
		return;
	}
	const startButton = document.getElementById("nia-start");
	const tossButton = document.getElementById("nia-toss");
	const pedalButton = document.getElementById("nia-pedal");
	const stage = canvas.parentElement;

	// ------------------------------------------------------------------
	// Settings, taken from the instrument where it has them
	// ------------------------------------------------------------------

	const noteNames = ["Hò", "Xự", "Xang", "Xê", "Cống"];
	// Lean (as a share of the basket's radius) to pick a note, and to
	// fall back to flat: the instrument's tiltOn / tiltOff hysteresis.
	const tiltOn = 0.42;
	const tiltOff = 0.3;
	// Above this much motion the note holds (tiltHoldMoving).
	const holdNoteMotion = 0.35;
	// The gesture window, in seconds (gestureWindow).
	const gestureWindow = 0.6;
	// Pointer speed (canvas pixels per second) for full motion.
	const fullSpeed = 900;
	// Roundness from line (shake) to circle (swirl).
	const circleStart = 0.3;
	const circleFull = 0.6;
	// The pedal (pedalTapTime, doubleTapTime) and the loop: one bar at
	// 80 bpm, 4 beats (loopTempo, loopBeatsPerBar, loopBars).
	const pedalTapTime = 0.3;
	const doubleTapTime = 0.4;
	const barSeconds = 4 * 60 / 80;
	// Rain voices: overlapping slices of each note's recording.
	const sliceSeconds = 2.4;
	const crossfadeSeconds = 0.6;
	const lookAheadSeconds = 1.0;
	// How fast the rain answers, and how long it rings after you stop
	// (normal, after a note change, and while the pedal is held).
	const rainAttack = 0.08;
	const rainRelease = 0.9;
	const oldNoteRelease = 1.6;
	const heldRelease = 3.5;

	// ------------------------------------------------------------------
	// Canvas and the basket's geometry
	// ------------------------------------------------------------------

	const width = 640;
	const height = 420;
	const centreX = width / 2;
	const centreY = height / 2 - 14;
	const drumRadius = 158;
	const trayRadius = 132;
	const context = canvas.getContext("2d");
	if (!context.roundRect) {
		context.roundRect = function (x, y, boxWidth, boxHeight) {
			this.rect(x, y, boxWidth, boxHeight);
		};
	}
	const pixelRatio = Math.min(window.devicePixelRatio || 1, 2);
	canvas.width = width * pixelRatio;
	canvas.height = height * pixelRatio;
	context.scale(pixelRatio, pixelRatio);

	// ------------------------------------------------------------------
	// State
	// ------------------------------------------------------------------

	let audio = null;
	let started = false;
	let loading = false;
	// The pointer, in canvas pixels, and whether it is over the stage.
	let pointerX = centreX;
	let pointerY = centreY;
	let pointerInside = false;
	let pointerDownTime = -1;
	let pointerDownX = 0;
	let pointerDownY = 0;
	const samples = [];
	// Keyboard: arrows lean, hold R to swirl, E to shake.
	const keysHeld = new Set();
	let keyboardPhase = 0;
	let keyboardLeanX = 0;
	let keyboardLeanY = 0;
	// The arrows stick: tap one to lean that way, tap it again for flat.
	let keyboardDirection = "";
	// Gestures, smoothed.
	let note = 0;
	let lean = 0;
	let leanX = 0;
	let leanY = 0;
	let shownLeanX = 0;
	let shownLeanY = 0;
	let motion = 0;
	let swirl = 0;
	let shake = 0;
	let swirlDirection = 1;
	let shakeAxisX = 1;
	let shakeAxisY = 0;
	let lastStrokeSign = 0;
	let lastShakeTime = 0;
	// Tosses in flight, the drum turn, and the pedal.
	let nextDrumIsKick = true;
	let pedalDown = false;
	let pedalDownTime = 0;
	let pedalHolding = false;
	let lastTapReleaseTime = -10;
	let loopLayers = [];
	let lastBarPeak = 0;
	let loopStartTime = 0;

	// ------------------------------------------------------------------
	// Small helpers
	// ------------------------------------------------------------------

	function clamp(value, low, high) {
		return Math.max(low, Math.min(high, value));
	}

	function smoothStep(edge0, edge1, value) {
		const t = clamp((value - edge0) / (edge1 - edge0), 0, 1);
		return t * t * (3 - 2 * t);
	}

	function approach(current, target, rate, seconds) {
		return current + (target - current) * (1 - Math.exp(-rate * seconds));
	}

	function now() {
		return performance.now() / 1000;
	}

	function decodeBase64(text) {
		const binary = atob(text);
		const bytes = new Uint8Array(binary.length);
		for (let index = 0; index < binary.length; index++) {
			bytes[index] = binary.charCodeAt(index);
		}
		return bytes.buffer;
	}

	// ------------------------------------------------------------------
	// Audio
	// ------------------------------------------------------------------

	// Records the live sound (not the loop) so a tap can loop the bar
	// that just ended. Keeps one bar plus a second of margin.
	const recorderSource = `
class NiaRecorder extends AudioWorkletProcessor {
	constructor() {
		super();
		this.size = Math.round(sampleRate * ${barSeconds + 1});
		this.bar = Math.round(sampleRate * ${barSeconds});
		this.ring = new Float32Array(this.size);
		this.write = 0;
		this.mark = 0;
		this.port.onmessage = (event) => {
			if (event.data === "mark") {
				this.mark = this.write;
			} else if (event.data === "grab") {
				const bar = new Float32Array(this.bar);
				const first = this.mark - this.bar + this.size;
				for (let index = 0; index < this.bar; index++) {
					bar[index] = this.ring[(first + index) % this.size];
				}
				this.port.postMessage(bar, [bar.buffer]);
			}
		};
	}
	process(inputs) {
		const input = inputs[0];
		if (input && input.length > 0) {
			const channel = input[0];
			for (let index = 0; index < channel.length; index++) {
				this.ring[this.write] = channel[index];
				this.write = (this.write + 1) % this.size;
			}
		}
		return true;
	}
}
registerProcessor("nia-recorder", NiaRecorder);
`;

	// Rejects if a promise takes longer than the given milliseconds.
	function withTimeout(promise, milliseconds, message) {
		return new Promise(function (resolve, reject) {
			const timer = setTimeout(function () {
				reject(new Error(message));
			}, milliseconds);
			promise.then(function (value) {
				clearTimeout(timer);
				resolve(value);
			}, function (error) {
				clearTimeout(timer);
				reject(error);
			});
		});
	}

	// The recorder for the loop. The AudioWorklet runs off the page's
	// thread, but browsers refuse to load it from a page opened straight
	// from disk (the ZIP), so the older ScriptProcessor stands in there.
	async function makeRecorder(audioContext, liveBus) {
		const silent = audioContext.createGain();
		silent.gain.value = 0;
		silent.connect(audioContext.destination);
		const fromDisk = window.location.protocol === "file:";
		if (audioContext.audioWorklet && !fromDisk) {
			try {
				const blob = new Blob([recorderSource],
					{ type: "application/javascript" });
				const url = URL.createObjectURL(blob);
				await withTimeout(audioContext.audioWorklet.addModule(url),
					2000, "the loop recorder took too long");
				const node = new AudioWorkletNode(audioContext,
					"nia-recorder", {
					numberOfInputs: 1,
					numberOfOutputs: 1,
					channelCount: 1,
					channelCountMode: "explicit",
				});
				liveBus.connect(node);
				node.connect(silent);
				node.port.onmessage = function (event) {
					addLoopLayer(event.data);
				};
				return {
					mark: function () {
						node.port.postMessage("mark");
					},
					grab: function () {
						node.port.postMessage("grab");
					},
				};
			} catch (error) {
				// Fall through to the ScriptProcessor.
			}
		}
		if (!audioContext.createScriptProcessor) {
			return null;
		}
		const rate = audioContext.sampleRate;
		const size = Math.round(rate * (barSeconds + 1));
		const barLength = Math.round(rate * barSeconds);
		const ring = new Float32Array(size);
		let write = 0;
		let mark = 0;
		const node = audioContext.createScriptProcessor(2048, 1, 1);
		node.onaudioprocess = function (event) {
			const input = event.inputBuffer.getChannelData(0);
			for (let index = 0; index < input.length; index++) {
				ring[write] = input[index];
				write = (write + 1) % size;
			}
		};
		liveBus.connect(node);
		node.connect(silent);
		return {
			mark: function () {
				mark = write;
			},
			grab: function () {
				const bar = new Float32Array(barLength);
				const first = mark - barLength + size;
				for (let index = 0; index < barLength; index++) {
					bar[index] = ring[(first + index) % size];
				}
				addLoopLayer(bar);
			},
		};
	}

	async function setUpAudio() {
		const AudioContextType = window.AudioContext
			|| window.webkitAudioContext;
		const audioContext = new AudioContextType();
		const compressor = audioContext.createDynamicsCompressor();
		compressor.threshold.value = -10;
		compressor.ratio.value = 4;
		const master = audioContext.createGain();
		master.gain.value = 0.9;
		master.connect(compressor);
		compressor.connect(audioContext.destination);
		const liveBus = audioContext.createGain();
		liveBus.connect(master);
		const loopBus = audioContext.createGain();
		loopBus.connect(master);

		const buffers = {};
		const names = Object.keys(clips.data);
		let decoded = 0;
		await withTimeout(Promise.all(names.map(async function (name) {
			const bytes = decodeBase64(clips.data[name]);
			buffers[name] = await new Promise(function (resolve, reject) {
				audioContext.decodeAudioData(bytes, resolve, reject);
			});
			decoded++;
			startButton.textContent = "Loading the sounds… " + decoded + "/"
				+ names.length;
		})), 15000, "the sounds took too long to load");

		const recorder = await makeRecorder(audioContext, liveBus);

		const rainVoices = clips.manifest.rain.map(function (name) {
			const gain = audioContext.createGain();
			gain.gain.value = 0;
			gain.connect(liveBus);
			return {
				buffer: buffers[name],
				gain: gain,
				level: 0,
				nextSliceTime: 0,
				active: false,
			};
		});

		return {
			context: audioContext,
			liveBus: liveBus,
			loopBus: loopBus,
			buffers: buffers,
			recorder: recorder,
			rainVoices: rainVoices,
		};
	}

	// An equal-power fade, for the crossfades between rain slices.
	function fadeCurve(rising) {
		const curve = new Float32Array(32);
		for (let index = 0; index < curve.length; index++) {
			const t = index / (curve.length - 1);
			curve[index] = rising ? Math.sin(t * Math.PI / 2)
				: Math.cos(t * Math.PI / 2);
		}
		return curve;
	}
	const fadeIn = fadeCurve(true);
	const fadeOut = fadeCurve(false);

	// Keeps each sounding rain voice supplied with overlapping slices of
	// its recording, so it never loops audibly.
	function scheduleRain() {
		const time = audio.context.currentTime;
		for (const voice of audio.rainVoices) {
			if (!voice.active) {
				continue;
			}
			if (voice.nextSliceTime < time) {
				voice.nextSliceTime = time + 0.02;
			}
			while (voice.nextSliceTime < time + lookAheadSeconds) {
				const start = voice.nextSliceTime;
				const source = audio.context.createBufferSource();
				source.buffer = voice.buffer;
				const envelope = audio.context.createGain();
				envelope.gain.value = 0;
				const longest = voice.buffer.duration - sliceSeconds - 0.1;
				const offset = 0.05 + Math.random() * Math.max(longest, 0);
				envelope.gain.setValueCurveAtTime(fadeIn, start,
					crossfadeSeconds);
				envelope.gain.setValueCurveAtTime(fadeOut,
					start + sliceSeconds - crossfadeSeconds, crossfadeSeconds);
				source.connect(envelope);
				envelope.connect(voice.gain);
				source.start(start, offset, sliceSeconds);
				voice.nextSliceTime = start + sliceSeconds - crossfadeSeconds;
			}
		}
	}

	// Before Play there is no sound yet: gestures still move the peanuts,
	// but stay silent.
	function playClip(name, level) {
		if (!audio) {
			return;
		}
		const source = audio.context.createBufferSource();
		source.buffer = audio.buffers[name];
		const gain = audio.context.createGain();
		gain.gain.value = level;
		source.connect(gain);
		gain.connect(audio.liveBus);
		source.start();
	}

	function pick(list) {
		return list[Math.floor(Math.random() * list.length)];
	}

	// ------------------------------------------------------------------
	// The loop (Looper.h): a tap loops the bar that ended when the foot
	// went down; each later tap adds the bar just played on top; a
	// double tap clears the loop.
	// ------------------------------------------------------------------

	function addLoopLayer(samplesOfBar) {
		const audioContext = audio.context;
		const buffer = audioContext.createBuffer(1, samplesOfBar.length,
			audioContext.sampleRate);
		buffer.copyToChannel(samplesOfBar, 0);
		let peak = 0;
		for (let index = 0; index < samplesOfBar.length; index++) {
			peak = Math.max(peak, Math.abs(samplesOfBar[index]));
		}
		lastBarPeak = peak;
		const source = audioContext.createBufferSource();
		source.buffer = buffer;
		source.loop = true;
		const gain = audioContext.createGain();
		gain.gain.value = 0;
		gain.gain.setTargetAtTime(1, audioContext.currentTime, 0.004);
		source.connect(gain);
		gain.connect(audio.loopBus);
		// The bar ended at the press, so it plays as the past delayed by
		// exactly one bar, in time however late the tap comes.
		const sincePress = audioContext.currentTime - pedalPressAudioTime;
		source.start(audioContext.currentTime, sincePress % barSeconds);
		if (loopLayers.length === 0) {
			loopStartTime = now() - sincePress % barSeconds;
		}
		loopLayers.push({ source: source, gain: gain });
	}

	function clearLoop() {
		const time = audio.context.currentTime;
		for (const layer of loopLayers) {
			layer.gain.gain.setTargetAtTime(0, time, 0.06);
			layer.source.stop(time + 0.4);
		}
		loopLayers = [];
	}

	let pedalPressAudioTime = 0;

	function pedalPress() {
		if (!started || pedalDown) {
			return;
		}
		pedalDown = true;
		pedalDownTime = now();
		pedalPressAudioTime = audio.context.currentTime;
		if (audio.recorder) {
			audio.recorder.mark();
		}
		pedalButton.classList.add("is-down");
	}

	function pedalRelease() {
		if (!pedalDown) {
			return;
		}
		pedalDown = false;
		pedalButton.classList.remove("is-down");
		const held = now() - pedalDownTime;
		if (pedalHolding) {
			pedalHolding = false;
			return;
		}
		if (held >= pedalTapTime) {
			return;
		}
		const gap = pedalDownTime - lastTapReleaseTime;
		if (gap <= doubleTapTime) {
			clearLoop();
			// A third quick tap is a single tap again.
			lastTapReleaseTime = -10;
			return;
		}
		lastTapReleaseTime = now();
		if (audio.recorder) {
			audio.recorder.grab();
		}
	}

	// ------------------------------------------------------------------
	// Peanuts: a little physics for the picture
	// ------------------------------------------------------------------

	const peanuts = [];
	for (let index = 0; index < 64; index++) {
		const radius = Math.sqrt(Math.random()) * (trayRadius - 18);
		const angle = Math.random() * Math.PI * 2;
		peanuts.push({
			x: Math.cos(angle) * radius,
			y: Math.sin(angle) * radius,
			z: 0,
			speedX: 0,
			speedY: 0,
			speedZ: 0,
			turn: Math.random() * Math.PI,
			size: 0.85 + Math.random() * 0.3,
		});
	}
	const tosses = [];

	function toss(strength) {
		if (!started) {
			return;
		}
		const tossHeight = clamp(strength, 0.25, 1);
		const airTime = 0.32 + 0.38 * tossHeight;
		const launchSpeed = 9.8 * airTime / 2;
		for (const peanut of peanuts) {
			if (Math.random() < 0.85) {
				peanut.speedZ = launchSpeed * (0.85 + Math.random() * 0.3);
				peanut.speedX += (Math.random() - 0.5) * 40;
				peanut.speedY += (Math.random() - 0.5) * 40;
			}
		}
		tosses.push({ landTime: now() + airTime, height: tossHeight });
	}

	function updatePeanuts(seconds, time) {
		// The tray slopes toward the lean; a swirl stirs; a shake jolts.
		const slopeX = shownLeanX * 520;
		const slopeY = shownLeanY * 520;
		for (const peanut of peanuts) {
			const distance = Math.hypot(peanut.x, peanut.y) + 0.001;
			const stirX = -peanut.y / distance * swirl * swirlDirection * 900;
			const stirY = peanut.x / distance * swirl * swirlDirection * 900;
			const onTray = peanut.z <= 0.0001;
			if (onTray) {
				peanut.speedX += (slopeX + stirX) * seconds;
				peanut.speedY += (slopeY + stirY) * seconds;
				peanut.speedX *= Math.exp(-3.2 * seconds);
				peanut.speedY *= Math.exp(-3.2 * seconds);
			}
			peanut.x += peanut.speedX * seconds;
			peanut.y += peanut.speedY * seconds;
			peanut.z += peanut.speedZ * seconds;
			peanut.speedZ -= 9.8 * seconds;
			if (peanut.z < 0) {
				peanut.z = 0;
				peanut.speedZ = 0;
			}
			peanut.turn += (peanut.speedX - peanut.speedY) * seconds * 0.02;
			const limit = trayRadius - 10;
			const reach = Math.hypot(peanut.x, peanut.y);
			if (reach > limit) {
				peanut.x *= limit / reach;
				peanut.y *= limit / reach;
				const normalX = peanut.x / limit;
				const normalY = peanut.y / limit;
				const outward = peanut.speedX * normalX
					+ peanut.speedY * normalY;
				if (outward > 0) {
					peanut.speedX -= 1.6 * outward * normalX;
					peanut.speedY -= 1.6 * outward * normalY;
				}
			}
		}
		// Push overlapping peanuts apart.
		for (let first = 0; first < peanuts.length; first++) {
			for (let second = first + 1; second < peanuts.length; second++) {
				const a = peanuts[first];
				const b = peanuts[second];
				const dx = b.x - a.x;
				const dy = b.y - a.y;
				const gap = Math.hypot(dx, dy);
				if (gap > 0 && gap < 11) {
					const push = (11 - gap) / 2 / gap;
					a.x -= dx * push;
					a.y -= dy * push;
					b.x += dx * push;
					b.y += dy * push;
				}
			}
		}
		// Landings ring the drum: kick and snare take turns.
		while (tosses.length > 0 && tosses[0].landTime <= time) {
			const landing = tosses.shift();
			const list = nextDrumIsKick ? clips.manifest.kick
				: clips.manifest.snare;
			nextDrumIsKick = !nextDrumIsKick;
			playClip(pick(list), 0.45 + 0.55 * landing.height);
		}
	}

	// ------------------------------------------------------------------
	// Gestures: lean, swirl and shake from the pointer (or the keys)
	// ------------------------------------------------------------------

	// The keys give a lean (smoothed, so it is not mistaken for a shake)
	// and, separately, a swirl or shake movement around the centre.
	function keyboardPointer(seconds) {
		const directions = {
			up: [0, -0.7],
			down: [0, 0.7],
			left: [-0.7, 0],
			right: [0.7, 0],
		};
		const target = directions[keyboardDirection] || [0, 0];
		const targetX = target[0];
		const targetY = target[1];
		keyboardLeanX = approach(keyboardLeanX, targetX, 10, seconds);
		keyboardLeanY = approach(keyboardLeanY, targetY, 10, seconds);
		keyboardPhase += seconds;
		let wobbleX = 0;
		let wobbleY = 0;
		if (keysHeld.has("swirl")) {
			wobbleX += 0.3 * Math.cos(keyboardPhase * 2 * Math.PI * 1.3);
			wobbleY += 0.3 * Math.sin(keyboardPhase * 2 * Math.PI * 1.3);
		}
		if (keysHeld.has("shake")) {
			wobbleX += 0.28 * Math.sin(keyboardPhase * 2 * Math.PI * 4);
		}
		return {
			leanX: centreX + keyboardLeanX * drumRadius,
			leanY: centreY + keyboardLeanY * drumRadius,
			moveX: centreX + wobbleX * drumRadius,
			moveY: centreY + wobbleY * drumRadius,
		};
	}

	function updateGestures(seconds, time) {
		let x = pointerX;
		let y = pointerY;
		let moveX = pointerX;
		let moveY = pointerY;
		const keyed = keyboardPointer(seconds);
		const usingKeys = keysHeld.size > 0 || keyboardDirection !== ""
			|| Math.hypot(keyboardLeanX, keyboardLeanY) > 0.02;
		if (usingKeys) {
			x = keyed.leanX;
			y = keyed.leanY;
			moveX = keyed.moveX;
			moveY = keyed.moveY;
		} else if (!pointerInside) {
			x = centreX;
			y = centreY;
			moveX = centreX;
			moveY = centreY;
		}
		samples.push({ time: time, x: moveX, y: moveY });
		while (samples.length > 0 && samples[0].time < time - gestureWindow) {
			samples.shift();
		}

		// Motion and roundness from the velocities over the window, like
		// the instrument's swirl/shake test on the sideways movement.
		let sumXX = 0;
		let sumYY = 0;
		let sumXY = 0;
		let speedSum = 0;
		let turnSum = 0;
		let count = 0;
		let lastVelocityX = 0;
		let lastVelocityY = 0;
		for (let index = 1; index < samples.length; index++) {
			const step = samples[index].time - samples[index - 1].time;
			if (step <= 0) {
				continue;
			}
			const velocityX = (samples[index].x - samples[index - 1].x) / step;
			const velocityY = (samples[index].y - samples[index - 1].y) / step;
			sumXX += velocityX * velocityX;
			sumYY += velocityY * velocityY;
			sumXY += velocityX * velocityY;
			speedSum += Math.hypot(velocityX, velocityY);
			turnSum += lastVelocityX * velocityY - lastVelocityY * velocityX;
			lastVelocityX = velocityX;
			lastVelocityY = velocityY;
			count++;
		}
		let targetMotion = 0;
		let roundness = 0;
		if (count > 2) {
			targetMotion = clamp(speedSum / count / fullSpeed, 0, 1);
			const trace = (sumXX + sumYY) / count;
			const spread = Math.sqrt(Math.pow((sumXX - sumYY) / count, 2)
				+ 4 * Math.pow(sumXY / count, 2));
			const along = (trace + spread) / 2;
			const across = Math.max((trace - spread) / 2, 0);
			roundness = along > 0 ? Math.sqrt(across / along) : 0;
			const axisAngle = 0.5 * Math.atan2(2 * sumXY, sumXX - sumYY);
			shakeAxisX = Math.cos(axisAngle);
			shakeAxisY = Math.sin(axisAngle);
			swirlDirection = turnSum >= 0 ? 1 : -1;
		}
		const swirlShare = smoothStep(circleStart, circleFull, roundness);
		motion = approach(motion, targetMotion, 12, seconds);
		swirl = approach(swirl, targetMotion * swirlShare, 10, seconds);
		shake = approach(shake, targetMotion * (1 - swirlShare), 14, seconds);

		// Each turn of a shake throws a burst of grain.
		if (samples.length > 2) {
			const last = samples[samples.length - 1];
			const before = samples[samples.length - 3];
			const along = (last.x - before.x) * shakeAxisX
				+ (last.y - before.y) * shakeAxisY;
			const sign = Math.sign(along);
			if (sign !== 0 && sign !== lastStrokeSign) {
				if (shake > 0.18 && time - lastShakeTime > 0.11) {
					playClip(pick(clips.manifest.shake), 0.25 + 0.75 * shake);
					for (const peanut of peanuts) {
						peanut.speedX += sign * shakeAxisX * 60 * shake;
						peanut.speedY += sign * shakeAxisY * 60 * shake;
					}
					lastShakeTime = time;
				}
				lastStrokeSign = sign;
			}
		}

		// Lean picks the note (with hysteresis, and held while moving).
		const offsetX = (x - centreX) / drumRadius;
		const offsetY = (y - centreY) / drumRadius;
		lean = Math.min(Math.hypot(offsetX, offsetY), 1);
		const scale = lean > 0 ? lean / Math.hypot(offsetX, offsetY) : 0;
		leanX = offsetX * scale;
		leanY = offsetY * scale;
		shownLeanX = approach(shownLeanX, leanX * 0.6, 6, seconds);
		shownLeanY = approach(shownLeanY, leanY * 0.6, 6, seconds);
		if (motion < holdNoteMotion || usingKeys) {
			let wanted = note;
			if (lean > tiltOn) {
				// Clock angle: 0 at 12 o'clock, clockwise.
				const clock = (Math.atan2(offsetX, -offsetY) * 180 / Math.PI
					+ 360) % 360;
				wanted = 1 + Math.floor(((clock + 45) % 360) / 90);
			} else if (lean < tiltOff) {
				wanted = 0;
			}
			if (wanted !== note && started) {
				changeNote(wanted);
			}
			note = wanted;
		}
	}

	function changeNote(newNote) {
		const old = audio.rainVoices[note];
		old.gain.gain.cancelScheduledValues(audio.context.currentTime);
		old.gain.gain.setTargetAtTime(0, audio.context.currentTime,
			pedalHolding ? heldRelease : oldNoteRelease);
		old.level = 0;
	}

	function updateRain() {
		const time = audio.context.currentTime;
		// Any movement rings the rain (rainOnAnyMotion); a swirl most.
		const amount = clamp(swirl * 1.1 + shake * 0.55, 0, 1);
		const level = 0.9 * Math.pow(amount, 0.8);
		const voice = audio.rainVoices[note];
		if (level > 0.01) {
			voice.active = true;
		}
		if (Math.abs(level - voice.level) > 0.01
			|| (level === 0 && voice.level !== 0)) {
			const rising = level > voice.level;
			const release = pedalHolding ? heldRelease : rainRelease;
			voice.gain.gain.cancelScheduledValues(time);
			voice.gain.gain.setTargetAtTime(level, time,
				rising ? rainAttack : release);
			voice.level = level < 0.01 ? 0 : level;
		}
		// Voices that have faded out stop asking for slices.
		for (let index = 0; index < audio.rainVoices.length; index++) {
			const other = audio.rainVoices[index];
			const quiet = index !== note || other.level === 0;
			if (other.active && quiet && other.gain.gain.value < 0.002) {
				other.active = false;
			}
		}
	}

	// ------------------------------------------------------------------
	// Drawing
	// ------------------------------------------------------------------

	function drawBasket() {
		context.save();
		context.translate(centreX + shownLeanX * 10, centreY + shownLeanY * 10);
		// The drum looks squashed along the way it leans.
		const amount = Math.hypot(shownLeanX, shownLeanY);
		const axis = Math.atan2(shownLeanY, shownLeanX);
		context.rotate(axis);
		context.scale(1 - 0.16 * amount, 1);
		context.rotate(-axis);

		// The electronics compartment, at 6 o'clock.
		context.fillStyle = "#cfa974";
		context.strokeStyle = "#8a6a3e";
		context.lineWidth = 2;
		context.beginPath();
		context.roundRect(-58, drumRadius - 24, 116, 44, 8);
		context.fill();
		context.stroke();
		context.fillStyle = "#3b4a3f";
		context.fillRect(-40, drumRadius - 2, 80, 16);
		context.fillStyle = "#d9534f";
		context.fillRect(-30, drumRadius + 2, 18, 3);
		context.fillStyle = "#4a7bd0";
		context.fillRect(-6, drumRadius + 8, 22, 3);

		// The plywood drum, with its laser-cut slots.
		context.beginPath();
		context.arc(0, 0, drumRadius, 0, Math.PI * 2);
		context.fillStyle = "#dcbb87";
		context.fill();
		context.strokeStyle = "#8a6a3e";
		context.stroke();
		context.fillStyle = "#9c7a48";
		for (let slot = 0; slot < 16; slot++) {
			context.save();
			context.rotate(slot * Math.PI / 8 + 0.2);
			context.fillRect(-9, -drumRadius + 7, 18, 4);
			context.restore();
		}

		// The bamboo tray, woven, darker on the side that dips.
		context.save();
		context.beginPath();
		context.arc(0, 0, trayRadius, 0, Math.PI * 2);
		context.clip();
		context.fillStyle = "#b58a4c";
		context.fillRect(-trayRadius, -trayRadius, trayRadius * 2,
			trayRadius * 2);
		context.lineWidth = 7;
		for (let strip = -trayRadius; strip < trayRadius; strip += 14) {
			context.strokeStyle = (strip / 14) % 2 === 0
				? "rgba(255, 230, 180, 0.22)" : "rgba(90, 60, 25, 0.18)";
			context.beginPath();
			context.moveTo(strip, -trayRadius);
			context.lineTo(strip + trayRadius, trayRadius);
			context.stroke();
			context.beginPath();
			context.moveTo(strip + trayRadius, -trayRadius);
			context.lineTo(strip, trayRadius);
			context.stroke();
		}
		const shadow = context.createLinearGradient(
			-shownLeanX * trayRadius, -shownLeanY * trayRadius,
			shownLeanX * trayRadius, shownLeanY * trayRadius);
		shadow.addColorStop(0, "rgba(255, 245, 220, "
			+ (0.25 * amount).toFixed(3) + ")");
		shadow.addColorStop(1, "rgba(40, 25, 10, "
			+ (0.45 * amount).toFixed(3) + ")");
		context.fillStyle = shadow;
		context.fillRect(-trayRadius, -trayRadius, trayRadius * 2,
			trayRadius * 2);
		context.restore();
		context.lineWidth = 3;
		context.strokeStyle = "#7a5a30";
		context.beginPath();
		context.arc(0, 0, trayRadius, 0, Math.PI * 2);
		context.stroke();

		// Peanuts: shadows first, then the nuts, higher ones larger.
		for (const peanut of peanuts) {
			if (peanut.z > 0.01) {
				context.fillStyle = "rgba(40, 25, 10, 0.25)";
				context.beginPath();
				context.ellipse(peanut.x + 3, peanut.y + 3, 6, 4, peanut.turn,
					0, Math.PI * 2);
				context.fill();
			}
		}
		const sorted = peanuts.slice().sort(function (a, b) {
			return a.z - b.z;
		});
		for (const peanut of sorted) {
			const lift = 1 + peanut.z * 0.8;
			const lengthRadius = 6.5 * peanut.size * lift;
			const widthRadius = 4.6 * peanut.size * lift;
			context.save();
			context.translate(peanut.x, peanut.y - peanut.z * 70);
			context.rotate(peanut.turn);
			context.fillStyle = "#efe2bf";
			context.strokeStyle = "#b99d6a";
			context.lineWidth = 1;
			context.beginPath();
			context.ellipse(0, 0, lengthRadius, widthRadius, 0, 0, Math.PI * 2);
			context.fill();
			context.stroke();
			context.fillStyle = "rgba(255, 255, 255, 0.45)";
			context.beginPath();
			context.ellipse(-lengthRadius * 0.3, -widthRadius * 0.3,
				lengthRadius * 0.35, widthRadius * 0.3, 0, 0, Math.PI * 2);
			context.fill();
			context.restore();
		}
		context.restore();
	}

	function drawLabel(text, x, y, size, weight, colour, align) {
		context.font = weight + " " + size + "px Nunito, ui-rounded, "
			+ "system-ui, -apple-system, 'Segoe UI', sans-serif";
		context.fillStyle = colour;
		context.textAlign = align;
		context.fillText(text, x, y);
	}

	function drawDisplay(time) {
		// The note, top right, as in the demo video.
		context.fillStyle = "rgba(59, 48, 38, 0.88)";
		context.beginPath();
		context.roundRect(width - 118, 14, 104, 62, 10);
		context.fill();
		drawLabel("note", width - 66, 36, 13, "400", "#e6d8bd", "center");
		drawLabel(noteNames[note], width - 66, 64, 24, "700", "#fbf6ec",
			"center");

		// The clock: which way to lean for which note.
		const marks = [[0, -1, 1], [1, 0, 2], [0, 1, 3], [-1, 0, 4]];
		for (const mark of marks) {
			const x = centreX + mark[0] * (drumRadius + 30);
			const y = centreY + mark[1] * (drumRadius + 30) + 5;
			const lit = note === mark[2];
			drawLabel(noteNames[mark[2]], x, y, 14, lit ? "700" : "500",
				lit ? "#4f6b45" : "rgba(59, 48, 38, 0.6)", "center");
		}
		drawLabel(note === 0 ? "flat: Hò" : "", centreX, height - 8, 12, "500",
			"rgba(59, 48, 38, 0.6)", "center");

		// Swirl and shake meters, top left.
		const meters = [["swirl", swirl], ["shake", shake]];
		meters.forEach(function (meter, index) {
			const y = 24 + index * 22;
			drawLabel(meter[0], 16, y + 4, 12, "500", "#5c4d3e", "left");
			context.fillStyle = "rgba(59, 48, 38, 0.14)";
			context.fillRect(62, y - 6, 90, 8);
			context.fillStyle = index === 0 ? "#3f6679" : "#c08a3e";
			context.fillRect(62, y - 6, 90 * clamp(meter[1], 0, 1), 8);
		});

		// The loop, bottom left: layers and where the bar is.
		const loopText = loopLayers.length === 0 ? "loop: off"
			: "loop: " + loopLayers.length
				+ (loopLayers.length === 1 ? " layer" : " layers");
		drawLabel(loopText, 16, height - 16, 13, "700",
			loopLayers.length ? "#4f6b45" : "#5c4d3e", "left");
		if (loopLayers.length > 0) {
			const phase = ((time - loopStartTime) % barSeconds) / barSeconds;
			for (let beat = 0; beat < 4; beat++) {
				const on = Math.floor(phase * 4) === beat;
				context.fillStyle = on ? "#4f6b45"
					: "rgba(59, 48, 38, 0.2)";
				context.beginPath();
				context.arc(110 + beat * 14, height - 20, 4, 0, Math.PI * 2);
				context.fill();
			}
		}
		if (pedalHolding) {
			drawLabel("pedal held: ringing longer", width - 16, height - 16, 13,
				"700", "#4f6b45", "right");
		}
	}

	function draw(time) {
		context.clearRect(0, 0, width, height);
		const background = context.createRadialGradient(centreX, centreY, 40,
			centreX, centreY, width * 0.7);
		background.addColorStop(0, "#f7f0e2");
		background.addColorStop(1, "#e6d8bd");
		context.fillStyle = background;
		context.fillRect(0, 0, width, height);
		drawBasket();
		drawDisplay(time);
	}

	// ------------------------------------------------------------------
	// The frame loop
	// ------------------------------------------------------------------

	let lastFrame = now();
	let frameCount = 0;
	let lastError = "";
	let lastErrorTime = -100;

	// The next frame is asked for first, so an error in one frame can't
	// stop the animation; the error is shown small on the canvas.
	function frame() {
		requestAnimationFrame(frame);
		frameCount++;
		const time = now();
		const seconds = Math.min(time - lastFrame, 0.05);
		lastFrame = time;
		try {
			updateGestures(seconds, time);
			if (started) {
				if (pedalDown && !pedalHolding
					&& time - pedalDownTime >= pedalTapTime) {
					pedalHolding = true;
				}
				updateRain();
				scheduleRain();
			}
			updatePeanuts(seconds, time);
		} catch (error) {
			reportError(error);
		}
		try {
			draw(time);
			if (lastError && time - lastErrorTime < 8) {
				drawLabel(lastError.slice(0, 80), width / 2, height - 30, 11,
					"400", "#a33a2a", "center");
			}
		} catch (error) {
			reportError(error);
		}
		window.niaState = {
			note: noteNames[note],
			swirl: swirl,
			shake: shake,
			loopLayers: loopLayers.length,
			lastBarPeak: lastBarPeak,
			rainVoicesSounding: audio ? audio.rainVoices.filter(function (v) {
				return v.active;
			}).length : 0,
			started: started,
			frames: frameCount,
			audioState: audio ? audio.context.state : "none",
			audioTime: audio ? audio.context.currentTime : 0,
			error: lastError,
		};
	}

	function reportError(error) {
		const message = "player error: " + (error && error.message
			? error.message : String(error));
		if (message !== lastError) {
			console.error("Nia player:", error);
		}
		lastError = message;
		lastErrorTime = now();
	}

	requestAnimationFrame(frame);

	// ------------------------------------------------------------------
	// Input
	// ------------------------------------------------------------------

	function canvasPoint(event) {
		const box = canvas.getBoundingClientRect();
		return {
			x: (event.clientX - box.left) / box.width * width,
			y: (event.clientY - box.top) / box.height * height,
		};
	}

	async function start() {
		if (started || loading) {
			return;
		}
		loading = true;
		startButton.textContent = "Loading the sounds…";
		try {
			audio = await setUpAudio();
			audio.context.resume();
			started = true;
			stage.classList.add("is-playing");
			startButton.hidden = true;
			tossButton.disabled = false;
			pedalButton.disabled = !audio.recorder;
			if (!audio.recorder) {
				pedalButton.textContent = "Pedal (needs a newer browser)";
			}
		} catch (error) {
			startButton.textContent = "Sound could not start: "
				+ (error && error.message ? error.message : error)
				+ " (click to retry)";
			reportError(error);
		}
		loading = false;
	}

	startButton.addEventListener("click", start);

	canvas.addEventListener("pointermove", function (event) {
		keyboardDirection = "";
		const point = canvasPoint(event);
		pointerX = point.x;
		pointerY = point.y;
		pointerInside = true;
	});
	canvas.addEventListener("pointerleave", function () {
		pointerInside = false;
	});
	canvas.addEventListener("pointerdown", function (event) {
		if (!started) {
			start();
			return;
		}
		const point = canvasPoint(event);
		pointerX = point.x;
		pointerY = point.y;
		pointerInside = true;
		pointerDownTime = now();
		pointerDownX = point.x;
		pointerDownY = point.y;
		canvas.setPointerCapture(event.pointerId);
	});
	canvas.addEventListener("pointerup", function (event) {
		if (pointerDownTime < 0) {
			return;
		}
		const point = canvasPoint(event);
		const moved = Math.hypot(point.x - pointerDownX,
			point.y - pointerDownY);
		const held = now() - pointerDownTime;
		pointerDownTime = -1;
		// A click (or a tap on a touch screen) without dragging is a toss;
		// holding it longer throws higher.
		if (moved < 12) {
			toss(0.3 + Math.min(held, 0.6) / 0.6 * 0.7);
		}
		if (event.pointerType !== "mouse") {
			pointerInside = false;
		}
	});

	tossButton.addEventListener("click", function () {
		toss(0.7);
	});
	pedalButton.addEventListener("pointerdown", function (event) {
		event.preventDefault();
		pedalPress();
	});
	pedalButton.addEventListener("pointerup", pedalRelease);
	pedalButton.addEventListener("pointerleave", pedalRelease);

	// Keys work while the player is on screen (Space only once it has
	// started, so it still scrolls the page before that). Physical key
	// codes, so Caps Lock and other keyboard layouts don't matter.
	const keyNames = {
		ArrowUp: "up",
		ArrowDown: "down",
		ArrowLeft: "left",
		ArrowRight: "right",
		KeyR: "swirl",
		KeyE: "shake",
	};

	function stageOnScreen() {
		const box = stage.getBoundingClientRect();
		return box.bottom > 80 && box.top < window.innerHeight - 80;
	}

	window.addEventListener("keydown", function (event) {
		const code = event.code;
		const isPlayKey = code === "Space" || code === "KeyT"
			|| code in keyNames;
		if (!isPlayKey || event.metaKey || event.ctrlKey || event.altKey
			|| !stageOnScreen()) {
			return;
		}
		if (!started) {
			// Any play key but Space starts the sound.
			if (code !== "Space") {
				event.preventDefault();
				start();
			}
			return;
		}
		event.preventDefault();
		if (event.repeat) {
			return;
		}
		const name = keyNames[code];
		if (code === "Space") {
			pedalPress();
		} else if (code === "KeyT") {
			toss(0.7);
		} else if (name === "swirl" || name === "shake") {
			keysHeld.add(name);
		} else {
			keyboardDirection = keyboardDirection === name ? "" : name;
		}
	});
	window.addEventListener("keyup", function (event) {
		if (event.code === "Space") {
			pedalRelease();
		}
		if (event.code in keyNames) {
			keysHeld.delete(keyNames[event.code]);
		}
	});
	// Letting go of the window drops any held keys.
	window.addEventListener("blur", function () {
		keysHeld.clear();
		pedalRelease();
	});
})();
