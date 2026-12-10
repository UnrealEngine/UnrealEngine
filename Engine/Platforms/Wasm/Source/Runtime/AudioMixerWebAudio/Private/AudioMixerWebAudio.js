// @ts-check
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// The page side of AudioMixerWebAudio.cpp, linked with --js-library. Runs on the browser's main thread. The page resumes
// Module.ueAudioContext on the player's first gesture (Build/Web/page/audio.ts).

addToLibrary({
	/** The context and a worklet node over the ring. Returns the context's sample rate, or 0 without WebAudio. */
	AudioMixerWebAudio_Create: function (RingOffset, StateOffset, RingFrames, SampleRate) {
		if (typeof AudioContext === "undefined" || typeof AudioWorkletNode === "undefined") {
			console.log("WebAudio: not available");
			return 0;
		}
		// iOS mutes the default "ambient" session with the silent switch; a game is "playback"
		if (navigator.audioSession) {
			try { navigator.audioSession.type = "playback"; } catch (Error) { console.log("WebAudio: audio session type not set: " + Error); }
		}
		let Context;
		try {
			Context = new AudioContext({ sampleRate: SampleRate, latencyHint: "interactive" });
		} catch (Error) {
			console.log("WebAudio: no AudioContext: " + Error);
			return 0;
		}
		Module["ueAudioContext"] = Context;
		const Device = { Context: Context, Node: null, Closed: false };
		(Module["ueAudioDevices"] = Module["ueAudioDevices"] || {})[StateOffset] = Device;

		// The worklet's module, serialized so the page stages no extra file. Runs on the browser's audio thread.
		const WorkletModule = function () {
			class UEFeed extends AudioWorkletProcessor {
				constructor(Options) {
					super();
					const O = Options.processorOptions;
					this.Ring = new Float32Array(O.Buffer, O.Ring, O.Frames * 2);
					this.State = new Int32Array(O.Buffer, O.State, 4);
					this.Mask = O.Frames - 1;
				}
				process(Inputs, Outputs) {
					const Out = Outputs[0], L = Out[0], R = Out.length > 1 ? Out[1] : null, N = L.length;
					// State word 3 = 2 asks the worklet to stop before the ring is freed: it answers 3 and is not called again
					if (Atomics.load(this.State, 3) >= 2) {
						Atomics.store(this.State, 3, 3); L.fill(0); if (R) { R.fill(0); }
						return false;
					}
					const Read = Atomics.load(this.State, 0) >>> 0, Write = Atomics.load(this.State, 1) >>> 0;
					if (((Write - Read) >>> 0) < N) {
						L.fill(0); if (R) { R.fill(0); }
						if (Atomics.load(this.State, 3) !== 0) { Atomics.add(this.State, 2, 1); }
						return true;
					}
					for (let I = 0; I < N; ++I) {
						const K = ((Read + I) & this.Mask) * 2;
						L[I] = this.Ring[K]; if (R) { R[I] = this.Ring[K + 1]; }
					}
					Atomics.store(this.State, 0, (Read + N) | 0);
					return true;
				}
			}
			registerProcessor("ue-feed", UEFeed);
		};
		const Url = URL.createObjectURL(new Blob(["(" + WorkletModule.toString() + ")();"], { type: "application/javascript" }));
		Context.audioWorklet.addModule(Url).then(function () {
			if (Device.Closed) {
				return;   // torn down before the module loaded: no node over the freed ring
			}
			// The wasm memory is always a SharedArrayBuffer: Wasm builds link with pthreads and pages are cross-origin isolated
			const Node = new AudioWorkletNode(Context, "ue-feed", {
				numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [2],
				processorOptions: { Buffer: HEAPF32.buffer, Ring: RingOffset, State: StateOffset, Frames: RingFrames } });
			Node.connect(Context.destination);
			Device.Node = Node;
			console.log("WebAudio: worklet running at " + Context.sampleRate + " Hz, context " + Context.state);
		}).catch(function (Error) {
			console.log("WebAudio: worklet failed: " + Error);
		}).finally(function () {
			URL.revokeObjectURL(Url);
		});
		Context.resume();
		return Context.sampleRate | 0;
	},

	/** 1 while the device's worklet node exists (it may still read the ring), else 0. */
	AudioMixerWebAudio_HasNode: function (StateOffset) {
		const Devices = Module["ueAudioDevices"];
		const Device = Devices && Devices[StateOffset];
		return (Device && Device.Node && Device.Context.state !== "closed") ? 1 : 0;
	},

	/** Disconnects the node and closes the context, so no worklet reads the ring once it is freed. */
	AudioMixerWebAudio_Destroy: function (StateOffset) {
		const Devices = Module["ueAudioDevices"];
		const Device = Devices && Devices[StateOffset];
		if (!Device) {
			return;
		}
		Device.Closed = true;
		if (Device.Node) {
			try { Device.Node.disconnect(); } catch (Error) {}
		}
		if (Module["ueAudioContext"] === Device.Context) {
			delete Module["ueAudioContext"];
		}
		Device.Context.close().catch(function () {});
		delete Devices[StateOffset];
		console.log("WebAudio: context closed");
	},
});
