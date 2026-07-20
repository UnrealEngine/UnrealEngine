// Copyright Epic Games, Inc. All Rights Reserved.

#include "DSP/STFTProcessor.h"
#include "DSP/FloatArrayMath.h"

DEFINE_LOG_CATEGORY_STATIC(LogSTFTProcessor, Log, All);

namespace Audio
{

FSTFTProcessor::FSTFTProcessor() = default;
FSTFTProcessor::~FSTFTProcessor() = default;

void FSTFTProcessor::Initialize(int32 InWindowSize, int32 InFFTSize, int32 InHopSize, int32 InNumChannels)
{
	// Runtime validation
	if (InWindowSize <= 0 || !FMath::IsPowerOfTwo(InWindowSize))
	{
		UE_LOGF(LogSTFTProcessor, Error, "Invalid WindowSize %d (must be positive power of 2)", InWindowSize);
		return;
	}
	if (InFFTSize < InWindowSize || !FMath::IsPowerOfTwo(InFFTSize))
	{
		UE_LOGF(LogSTFTProcessor, Error, "Invalid FFTSize %d (must be >= WindowSize %d and power of 2)", InFFTSize, InWindowSize);
		return;
	}
	if (InHopSize <= 0 || InHopSize > InWindowSize / 4)
	{
		UE_LOGF(LogSTFTProcessor, Error, "Invalid HopSize %d (must be 1..%d for at least 4x window overlap)", InHopSize, InWindowSize / 4);
		return;
	}
	if (InNumChannels <= 0)
	{
		UE_LOGF(LogSTFTProcessor, Error, "Invalid NumChannels %d (must be > 0)", InNumChannels);
		return;
	}

	WindowSize = InWindowSize;
	FFTSize = InFFTSize;
	HopSize = InHopSize;
	NumChannels = InNumChannels;
	NumBins = FFTSize / 2;

	// Create modified FFT at the (potentially zero-padded) FFT size
	if (!ModFFT.Initialize(FFTSize))
	{
		UE_LOGF(LogSTFTProcessor, Error, "Failed to create ModifiedRealFFT for size %d", FFTSize);
		return;
	}

	// Create Hann analysis window (symmetric/non-periodic, WindowSize samples)
	AnalysisWindow = MakeUnique<FWindow>(EWindowType::Hann, WindowSize, 1, /*bIsPeriodic=*/ false);

	// Synthesis normalization: compensates for the overlap-add gain of two Hann windows.
	// Computed empirically from the Hann window at the given overlap factor.
	{
		const int32 OverlapFactor = WindowSize / HopSize;
		float WindowSqSum = 0.0f;
		for (int32 w = 0; w < OverlapFactor; ++w)
		{
			const float Phase = UE_PI * static_cast<float>(w * HopSize) / static_cast<float>(WindowSize);
			const float HannVal = 0.5f * (1.0f - FMath::Cos(2.0f * Phase));
			WindowSqSum += HannVal * HannVal;
		}
		SynthesisNormalization = 1.0f / WindowSqSum;
	}

	// Allocate per-channel state
	Channels.SetNum(NumChannels);
	for (FChannelState& Ch : Channels)
	{
		Ch.FFTBuffer.SetNumZeroed(FFTSize);           // Zero-padded input for FFT
		Ch.Spectrum.SetNumUninitialized(FFTSize);     // NumBins * 2 interleaved complex
		Ch.SynthesisFrame.SetNumUninitialized(FFTSize); // IFFT output (full FFTSize)
		Ch.OutputAccumulator.SetNumZeroed(WindowSize);  // Overlap-add (WindowSize only)
	}

	// Size circular buffers generously (several frames worth)
	const int32 BufferCapacity = WindowSize * NumChannels * 4;
	InputBuffer.SetCapacity(BufferCapacity);
	OutputBuffer.SetCapacity(BufferCapacity);

	// Pre-fill the output buffer with WindowSize frames of silence to cover
	// the initial fill period and phase misalignment between STFT hops and
	// arbitrary consumer block sizes.
	{
		const int32 PadSamples = WindowSize * NumChannels;
		FAlignedFloatBuffer Silence;
		Silence.SetNumZeroed(PadSamples);
		OutputBuffer.Push(Silence.GetData(), PadSamples);
	}

	bFrameAnalyzed = false;
	bInitialized = true;
}

void FSTFTProcessor::Reset()
{
	InputBuffer.SetCapacity(InputBuffer.GetCapacity());
	OutputBuffer.SetCapacity(OutputBuffer.GetCapacity());

	for (FChannelState& Ch : Channels)
	{
		FMemory::Memzero(Ch.OutputAccumulator.GetData(), Ch.OutputAccumulator.Num() * sizeof(float));
	}

	// Re-apply output padding (same as Initialize)
	{
		const int32 PadSamples = WindowSize * NumChannels;
		FAlignedFloatBuffer Silence;
		Silence.SetNumZeroed(PadSamples);
		OutputBuffer.Push(Silence.GetData(), PadSamples);
	}

	bFrameAnalyzed = false;
}

void FSTFTProcessor::PushAudio(TArrayView<const float> InInterleavedAudio)
{
	InputBuffer.Push(InInterleavedAudio.GetData(), InInterleavedAudio.Num());
}

bool FSTFTProcessor::HasNextFrame() const
{
	// Need a successful Initialize and WindowSize frames of interleaved audio
	return bInitialized && static_cast<int32>(InputBuffer.Num()) >= WindowSize * NumChannels;
}

void FSTFTProcessor::AnalyzeFrame()
{
	if (bFrameAnalyzed)
	{
		return;
	}

	check(HasNextFrame());

	// Peek interleaved data from input buffer (WindowSize frames)
	const int32 InterleavedSamples = WindowSize * NumChannels;
	FAlignedFloatBuffer PeekBuffer;
	PeekBuffer.SetNumUninitialized(InterleavedSamples);
	InputBuffer.Peek(PeekBuffer.GetData(), InterleavedSamples);

	// Deinterleave, window, zero-pad, and FFT each channel
	for (int32 Ch = 0; Ch < NumChannels; ++Ch)
	{
		FChannelState& State = Channels[Ch];
		float* FFTBuf = State.FFTBuffer.GetData();

		// Deinterleave this channel directly into the FFT buffer
		const float* InterleavedData = PeekBuffer.GetData();
		for (int32 Frame = 0; Frame < WindowSize; ++Frame)
		{
			FFTBuf[Frame] = InterleavedData[Frame * NumChannels + Ch];
		}

		// Apply analysis window to the first WindowSize samples
		AnalysisWindow->ApplyToBuffer(FFTBuf);

		// Zero-pad the remainder (WindowSize..FFTSize-1)
		if (FFTSize > WindowSize)
		{
			FMemory::Memzero(FFTBuf + WindowSize, (FFTSize - WindowSize) * sizeof(float));
		}

		// Forward modified FFT
		ModFFT.ForwardRealToComplex(FFTBuf, State.Spectrum.GetData());
	}

	bFrameAnalyzed = true;
}

TArrayView<float> FSTFTProcessor::GetSpectrum(int32 ChannelIndex)
{
	check(ChannelIndex >= 0 && ChannelIndex < NumChannels);

	// Lazily perform analysis on first access
	AnalyzeFrame();

	return TArrayView<float>(Channels[ChannelIndex].Spectrum.GetData(), NumBins * 2);
}

void FSTFTProcessor::SynthesizeFrame(int32 InInputAdvanceFrames)
{
	check(bFrameAnalyzed);

	for (int32 Ch = 0; Ch < NumChannels; ++Ch)
	{
		FChannelState& State = Channels[Ch];

		// Inverse modified FFT: complex -> real (produces FFTSize samples)
		ModFFT.InverseComplexToReal(State.Spectrum.GetData(), State.SynthesisFrame.GetData());

		// Take the first WindowSize samples from the IFFT output,
		// apply synthesis window, normalize, and overlap-add
		float* SynthData = State.SynthesisFrame.GetData();
		float* Acc = State.OutputAccumulator.GetData();

		// Apply synthesis window to the first WindowSize samples
		AnalysisWindow->ApplyToBuffer(SynthData);

		// Normalize and overlap-add
		for (int32 i = 0; i < WindowSize; ++i)
		{
			Acc[i] += SynthData[i] * SynthesisNormalization;
		}
	}

	// Copy HopSize frames from accumulators to output buffer (interleaved)
	for (int32 Frame = 0; Frame < HopSize; ++Frame)
	{
		for (int32 Ch = 0; Ch < NumChannels; ++Ch)
		{
			float Sample = Channels[Ch].OutputAccumulator[Frame];
			OutputBuffer.Push(&Sample, 1);
		}
	}

	// Shift accumulators left by HopSize
	for (FChannelState& State : Channels)
	{
		float* Acc = State.OutputAccumulator.GetData();
		const int32 RemainingFloats = WindowSize - HopSize;
		FMemory::Memmove(Acc, Acc + HopSize, RemainingFloats * sizeof(float));
		FMemory::Memzero(Acc + RemainingFloats, HopSize * sizeof(float));
	}

	// Advance input by the requested number of frames; a negative value means use HopSize.
	const int32 AdvanceFrames = (InInputAdvanceFrames >= 0) ? InInputAdvanceFrames : HopSize;
	InputBuffer.Pop(AdvanceFrames * NumChannels);

	bFrameAnalyzed = false;
}

int32 FSTFTProcessor::PopOutput(TArrayView<float> OutInterleavedAudio, int32 InMaxFrames)
{
	const int32 AvailableFrames = GetNumOutputFramesAvailable();
	const int32 FramesToPop = FMath::Min(InMaxFrames, AvailableFrames);
	const int32 SamplesToPop = FramesToPop * NumChannels;

	if (SamplesToPop > 0)
	{
		check(OutInterleavedAudio.Num() >= SamplesToPop);
		OutputBuffer.Pop(OutInterleavedAudio.GetData(), SamplesToPop);
	}

	return FramesToPop;
}

int32 FSTFTProcessor::GetNumOutputFramesAvailable() const
{
	if (NumChannels == 0)
	{
		return 0;
	}
	return static_cast<int32>(OutputBuffer.Num()) / NumChannels;
}

} // namespace Audio
