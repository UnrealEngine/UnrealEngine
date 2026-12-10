// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "DSP/AlignedBuffer.h"
#include "DSP/FFTAlgorithm.h"

#define UE_API SIGNALPROCESSING_API

namespace Audio
{

/** Modified Real FFT with half-bin frequency offset.
 *
 *  Wraps the engine's IFFTAlgorithm to produce a spectrum where bins are
 *  centered at (b + 0.5) * SampleRate / FFTSize instead of the standard
 *  b * SampleRate / FFTSize. This eliminates the purely-real DC and Nyquist
 *  bins, producing N/2 fully-complex bins instead of N/2+1 bins with
 *  real-only endpoints.
 *
 *  The half-bin offset is critical for spectral interpolation quality in
 *  phase vocoder pitch shifting. Without it, the centre-time rotation
 *  produces a (-1)^b alternating pattern that causes destructive cancellation
 *  during linear interpolation between adjacent bins.
 *
 *  Implementation: applies a pre-rotation of exp(-j * pi * n / N) to each
 *  input sample before the standard FFT, which shifts all bins by +0.5.
 *  The inverse applies the conjugate post-rotation.
 */
class FModifiedRealFFT
{
public:
	UE_API FModifiedRealFFT();
	UE_API ~FModifiedRealFFT();

	/** Initialize with the given FFT size. Must be a power of 2. */
	UE_API bool Initialize(int32 InFFTSize);

	/** Forward transform: real input -> complex output with half-bin offset.
	 *  Input: InFFTSize real samples.
	 *  Output: InFFTSize floats = InFFTSize/2 interleaved complex pairs [Re,Im,Re,Im,...].
	 *  (NOT InFFTSize+2 like standard real FFT — no DC/Nyquist special cases.) */
	UE_API void ForwardRealToComplex(const float* InReal, float* OutComplex);

	/** Inverse transform: complex input with half-bin offset -> real output.
	 *  Input: InFFTSize floats = InFFTSize/2 interleaved complex pairs.
	 *  Output: InFFTSize real samples. */
	UE_API void InverseComplexToReal(const float* InComplex, float* OutReal);

	int32 GetFFTSize() const { return FFTSize; }
	int32 GetNumBins() const { return FFTSize / 2; }

private:
	TUniquePtr<IFFTAlgorithm> FFT;
	int32 FFTSize = 0;

	// Pre-rotation table: exp(-j * pi * n / FFTSize) for n = 0..FFTSize-1
	// Stored as interleaved [cos, sin, cos, sin, ...]
	FAlignedFloatBuffer PreRotation;

	// Reused scratch; transforms on one instance must be serialized.
	FAlignedFloatBuffer CosModulated;
	FAlignedFloatBuffer SinModulated;
	FAlignedFloatBuffer SpecCos;
	FAlignedFloatBuffer SpecSin;
	FAlignedFloatBuffer ZFull;
	FAlignedFloatBuffer SpecP;
	FAlignedFloatBuffer SpecQ;
	FAlignedFloatBuffer TimP;
	FAlignedFloatBuffer TimQ;
};

} // namespace Audio

#undef UE_API
