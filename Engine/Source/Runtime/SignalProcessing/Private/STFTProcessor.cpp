// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/STFTProcessor.h"
#include "DSP/FloatArrayMath.h"

DEFINE_LOG_CATEGORY_STATIC(LogSTFTProcessor, Log, All);

namespace Audio
{

FSTFTProcessor::FSTFTProcessor() = default;
FSTFTProcessor::~FSTFTProcessor() = default;

void FSTFTProcessor::Initialize(int32 InWindowSize, int32 InFFTSize, int32 InHopSize, int32 InNumChannels)
{
	bInitialized = false;

	// Runtime validation
	if (InWindowSize < 4 || !FMath::IsPowerOfTwo(InWindowSize))
	{
		UE_LOGF(LogSTFTProcessor, Error, "Invalid WindowSize %d (must be a power of 2 >= 4)", InWindowSize);
		return;
	}
	if (InFFTSize < InWindowSize || !FMath::IsPowerOfTwo(InFFTSize))
	{
		UE_LOGF(LogSTFTProcessor, Error, "Invalid FFTSize %d (must be >= WindowSize %d and power of 2)", InFFTSize, InWindowSize);
		return;
	}
	if (InHopSize <= 0 || InHopSize > InWindowSize / 2)
	{
		UE_LOGF(LogSTFTProcessor, Error, "Invalid HopSize %d (must be 1..%d for at least 2x window overlap)", InHopSize, InWindowSize / 2);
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

	// Per-output-sample reciprocal of the overlap-add sum of squared window coefficients
	// (periodic in HopSize). Exact for any overlap >= 2.
	{
		FAlignedFloatBuffer WindowCoeff;
		WindowCoeff.Init(1.0f, WindowSize);
		AnalysisWindow->ApplyToBuffer(WindowCoeff.GetData());

		SynthesisNormalization.SetNumUninitialized(HopSize);
		for (int32 j = 0; j < HopSize; ++j)
		{
			float OverlapSum = 0.0f;
			for (int32 Pos = j; Pos < WindowSize; Pos += HopSize)
			{
				OverlapSum += WindowCoeff[Pos] * WindowCoeff[Pos];
			}
			SynthesisNormalization[j] = (OverlapSum > SMALL_NUMBER) ? (1.0f / OverlapSum) : 0.0f;
		}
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

	// Bounded queues. PushAudio reports partial acceptance; HasNextFrame also
	// checks output capacity so synthesis can never discard a completed hop.
	const int32 BufferCapacity = WindowSize * NumChannels * 4;
	InputBuffer.SetCapacity(BufferCapacity);
	OutputBuffer.SetCapacity(BufferCapacity);
	PeekBuffer.SetNumUninitialized(WindowSize * NumChannels);
	// A full output queue reaches back BufferCapacity / HopSize hops, plus the half window
	// and the interpolation neighbour.
	FrameWindowStarts.SetNumZeroed((BufferCapacity / NumChannels + WindowSize) / HopSize + 2);
	bInitialized = true;
	Reset();
}

void FSTFTProcessor::Reset()
{
	if (!bInitialized)
	{
		return;
	}
	InputBuffer.Reserve(0, false);
	OutputBuffer.Reserve(0, false);
	PendingInputAdvanceFrames = 0;

	for (FChannelState& Ch : Channels)
	{
		FMemory::Memzero(Ch.OutputAccumulator.GetData(), Ch.OutputAccumulator.Num() * sizeof(float));
	}

	// Start analysis before sample zero so leading samples receive the full set
	// of overlapping windows. At speed=1 the preroll plus the output hop of
	// silence preserves the reported WindowSize latency, even if HopSize does not divide WindowSize.
	InputBuffer.PushZeros((WindowSize - HopSize) * NumChannels);
	OutputBuffer.PushZeros(HopSize * NumChannels);
	NextFrameWindowStart = -(WindowSize - HopSize);
	NumFramesSynthesized = 0;
	bFrameAnalyzed = false;
}

int32 FSTFTProcessor::PushAudio(TArrayView<const float> InInterleavedAudio)
{
	if (!bInitialized)
	{
		return 0;
	}
	check(InInterleavedAudio.Num() % NumChannels == 0);
	const int32 NumFrames = InInterleavedAudio.Num() / NumChannels;
	const int32 SkippedFrames = FMath::Min(NumFrames, PendingInputAdvanceFrames);
	PendingInputAdvanceFrames -= SkippedFrames;
	const TArrayView<const float> Remaining = InInterleavedAudio.RightChop(SkippedFrames * NumChannels);
	const int32 FramesToPush = FMath::Min(Remaining.Num() / NumChannels, static_cast<int32>(InputBuffer.Remainder()) / NumChannels);
	return SkippedFrames + InputBuffer.Push(Remaining.GetData(), FramesToPush * NumChannels) / NumChannels;
}

bool FSTFTProcessor::HasNextFrame() const
{
	return bInitialized && PendingInputAdvanceFrames == 0
		&& static_cast<int32>(InputBuffer.Num()) >= WindowSize * NumChannels
		&& static_cast<int32>(OutputBuffer.Remainder()) >= HopSize * NumChannels;
}

int32 FSTFTProcessor::GetInputFramesNeededForNextFrame(int64 InAdditionalAdvanceFrames) const
{
	if (!bInitialized)
	{
		return 0;
	}
	check(InAdditionalAdvanceFrames >= 0);
	const int64 Needed = WindowSize + InAdditionalAdvanceFrames + PendingInputAdvanceFrames - InputBuffer.Num() / NumChannels;
	return static_cast<int32>(FMath::Clamp<int64>(Needed, 0, MAX_int32));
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
	check(OutputBuffer.Remainder() >= static_cast<uint32>(HopSize * NumChannels));

	for (int32 Ch = 0; Ch < NumChannels; ++Ch)
	{
		FChannelState& State = Channels[Ch];

		// Inverse modified FFT: complex -> real (produces FFTSize samples)
		ModFFT.InverseComplexToReal(State.Spectrum.GetData(), State.SynthesisFrame.GetData());

		// Window the first WindowSize samples of the IFFT output and overlap-add them.
		float* SynthData = State.SynthesisFrame.GetData();
		float* Acc = State.OutputAccumulator.GetData();
		AnalysisWindow->ApplyToBuffer(SynthData);
		for (int32 i = 0; i < WindowSize; ++i)
		{
			Acc[i] += SynthData[i];
		}
	}

	// Copy HopSize frames from accumulators to output buffer (interleaved), dividing each
	// output sample by its overlap-add window-power sum S(n).
	for (int32 Frame = 0; Frame < HopSize; ++Frame)
	{
		const float Norm = SynthesisNormalization[Frame];
		for (int32 Ch = 0; Ch < NumChannels; ++Ch)
		{
			float Sample = Channels[Ch].OutputAccumulator[Frame] * Norm;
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
	const int32 AdvancedFrames = InputBuffer.Pop(AdvanceFrames * NumChannels) / NumChannels;
	PendingInputAdvanceFrames = AdvanceFrames - AdvancedFrames;

	FrameWindowStarts[NumFramesSynthesized % FrameWindowStarts.Num()] = NextFrameWindowStart;
	NextFrameWindowStart += AdvanceFrames;
	++NumFramesSynthesized;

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

int64 FSTFTProcessor::GetFrameWindowStart(int64 FrameIndex) const
{
	if (FrameIndex < 0)
	{
		return -(WindowSize - HopSize) + FrameIndex * HopSize;
	}
	if (FrameIndex == NumFramesSynthesized)
	{
		return NextFrameWindowStart;
	}
	check(FrameIndex < NumFramesSynthesized && FrameIndex >= NumFramesSynthesized - FrameWindowStarts.Num());
	return FrameWindowStarts[FrameIndex % FrameWindowStarts.Num()];
}

double FSTFTProcessor::GetOutputSourcePosition() const
{
	if (!bInitialized)
	{
		return 0.0;
	}

	// The output queue starts with one hop of preroll, and frame K's synthesis window starts
	// at output (K + 1) * HopSize. Map centre to centre between neighbouring frames.
	const int64 NextOutputFrame = (NumFramesSynthesized + 1) * HopSize - GetNumOutputFramesAvailable();
	const double FramePosition = static_cast<double>(NextOutputFrame - HopSize - WindowSize / 2) / HopSize;
	const int64 Frame = FMath::FloorToInt64(FramePosition);
	const double Alpha = FramePosition - static_cast<double>(Frame);
	const double WindowStart = FMath::Lerp(static_cast<double>(GetFrameWindowStart(Frame)), static_cast<double>(GetFrameWindowStart(Frame + 1)), Alpha);
	return WindowStart + WindowSize / 2;
}

} // namespace Audio
