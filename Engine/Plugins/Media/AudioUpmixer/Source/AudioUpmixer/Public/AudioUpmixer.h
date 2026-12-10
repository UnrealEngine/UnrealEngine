// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IMediaAudioSample.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

/** Output channel layouts. */
enum class EAudioUpmixLayout : uint8
{
	/** FL, FR, C, LFE, SL, SR */
	Surround_5_1,

	/** FL, FR, C, LFE, SL, SR, BL, BR */
	Surround_7_1,
};

/** Configuration of an upmixer instance. */
struct FAudioUpmixConfig
{
	/** The channel layout to upmix to. */
	EAudioUpmixLayout Layout = EAudioUpmixLayout::Surround_5_1;

	/**
	 * Whether to feed the LFE channel.
	 * If false, the LFE channel is silent and all bass remains in the main channels.
	 * If true, bass is moved from the main channels to the LFE channel, see LfeLowEndHz and LfeUpperEndHz.
	 * Only the coherent part of the bass is moved, at its full level whether it is centered or panned.
	 * Bass that is out of phase stays in the main channels, because it would cancel in the mono LFE channel. Bass of
	 * unequal levels and opposite phase is partly coherent, so part of it is moved.
	 */
	bool bUseLfe = false;

	/**
	 * Below this frequency in Hz the bass is only in the LFE channel. Only used if bUseLfe is set.
	 * Between this and LfeUpperEndHz the bass is cross faded from the LFE channel to the main channels.
	 */
	float LfeLowEndHz = 40.0f;

	/**
	 * Above this frequency in Hz there is no bass in the LFE channel. Only used if bUseLfe is set.
	 * Higher values pull more of the kick drum, bass guitar and the low end of voices into the LFE channel.
	 */
	float LfeUpperEndHz = 90.0f;

	/**
	 * Gain of the LFE channel in dB, on top of OutputGainDb. Only used if bUseLfe is set.
	 * At 0 dB the bass that is moved to the LFE channel keeps the level it had in the main channels. By convention, AV
	 * receivers and surround decoders play the LFE channel 10 dB louder than the main channels, so the default of -10 dB
	 * keeps the bass at its original level on such systems. Use 0 dB for playback systems that do not add this gain.
	 */
	float LfeGainDb = -10.0f;

	/**
	 * Gain applied to all output channels in dB.
	 * The upmix preserves energy (with SurroundGainDb at 0): per frequency bin, the main output channels together carry the
	 * energy of the two input channels, so at 0 dB the upmix plays at the level of the stereo input. Content that is
	 * identical in left and right then ends up 3 dB louder in the center channel than in each input channel, so full scale
	 * mono content exceeds full scale in the center.
	 * At the default of 0 dB clipping may therefore occur. Users are advised to adjust this value to suit their needs,
	 * for example -3 dB to give the center channel enough headroom.
	 */
	float OutputGainDb = 0.0f;

	/**
	 * Additional gain in dB of the generated surround channels (SL, SR and, for 7.1, BL, BR), on top of OutputGainDb.
	 * Below 0 dB the upmix no longer preserves energy for content that is steered to the surround channels, in exchange
	 * for keeping the surround channels from sounding too prominent.
	 */
	float SurroundGainDb = -1.5f;
};

/**
 * Upmixes stereo floating point media audio samples to 5.1 or 7.1.
 *
 * Every input sample yields exactly one output sample with the same number of frames, time, duration, timecode,
 * sample rate and output protection. The upmix needs lookahead, so the audio content of an output sample is
 * produced from later input. Outputs therefore become available with a delay, and the remaining ones are drained
 * with Flush(). The total number of frames returned equals the total number of frames passed in.
 *
 * The channel order of the output is the one of the media framework (see FMediaAudioResampler):
 * 5.1: FL FR C LFE SL SR, 7.1: FL FR C LFE SL SR BL BR.
 *
 * Instances are not thread safe.
 */
class AUDIOUPMIXER_API FAudioUpmixer
{
public:
	FAudioUpmixer();
	~FAudioUpmixer();

	FAudioUpmixer(const FAudioUpmixer&) = delete;
	FAudioUpmixer& operator=(const FAudioUpmixer&) = delete;

	/**
	 * Sets the configuration. Discards all internal DSP state. Must succeed once before samples can be processed.
	 * The first call also sets up the FFT, which is the only part of the construction that can fail.
	 *
	 * @return false (and keeps the previous configuration) if input or output is still pending
	 *         (call Flush() until it returns null or call Reset() first), the configuration is invalid or no FFT
	 *         implementation is available (the SignalProcessing module could not be loaded, for example).
	 */
	bool Configure(const FAudioUpmixConfig& InConfig);

	/** Returns the current configuration. */
	const FAudioUpmixConfig& GetConfig() const;

	/**
	 * Processes one input sample.
	 *
	 * @return false if the sample was rejected: Configure() has not succeeded yet, it is not stereo float, it has no frames or more than 65536,
	 *         its sample rate is zero or differs from the samples before it (call Flush() or Reset() first), or draining was started with Flush().
	 */
	bool ProcessInput(const TSharedRef<IMediaAudioSample, ESPMode::ThreadSafe>& Sample);

	/** Whether an output sample can be retrieved with GetOutput(). */
	bool IsOutputAvailable() const;

	/** Retrieves the next output sample, or null if none is available. */
	TSharedPtr<IMediaAudioSample, ESPMode::ThreadSafe> GetOutput();

	/**
	 * Drains pending output. Returns one pending output sample per call, in order, until all are returned.
	 * After that it returns null and the upmixer is ready for a new stream.
	 * ProcessInput() is rejected between the first call and the one that returns null.
	 *
	 * @param bFadeOut If true, all output that is still pending (including samples that were produced but not yet
	 *        retrieved with GetOutput()) is attenuated by one linear ramp over its total number of frames, so that
	 *        the very last frame is zero. Only the first call of a flush sequence has an effect, later calls ignore it.
	 */
	TSharedPtr<IMediaAudioSample, ESPMode::ThreadSafe> Flush(bool bFadeOut);

	/** Discards all internal state, pending input and output without producing output. Keeps the configuration. */
	void Reset();

private:
	class FImpl;
	TUniquePtr<FImpl> Impl;
};
