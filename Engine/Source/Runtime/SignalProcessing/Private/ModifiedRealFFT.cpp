// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/ModifiedRealFFT.h"

DEFINE_LOG_CATEGORY_STATIC(LogModifiedRealFFT, Log, All);

namespace Audio
{

FModifiedRealFFT::FModifiedRealFFT() = default;
FModifiedRealFFT::~FModifiedRealFFT() = default;

bool FModifiedRealFFT::Initialize(int32 InFFTSize)
{
	check(InFFTSize > 0 && FMath::IsPowerOfTwo(InFFTSize));

	FFTSize = InFFTSize;

	FFFTSettings FFTSettings;
	FFTSettings.Log2Size = FMath::CountTrailingZeros(FFTSize);
	FFTSettings.bArrays128BitAligned = true;
	FFTSettings.bEnableHardwareAcceleration = true;
	FFT = FFFTFactory::NewFFTAlgorithm(FFTSettings);

	if (!FFT.IsValid())
	{
		UE_LOGF(LogModifiedRealFFT, Error, "Failed to create FFT for size %d", FFTSize);
		return false;
	}

	// Precompute modulation: exp(-j * pi * n / N) for n = 0..N-1
	PreRotation.SetNumUninitialized(FFTSize * 2);
	for (int32 n = 0; n < FFTSize; ++n)
	{
		const float Phase = -UE_PI * static_cast<float>(n) / static_cast<float>(FFTSize);
		PreRotation[2 * n]     = FMath::Cos(Phase);
		PreRotation[2 * n + 1] = FMath::Sin(Phase);
	}

	// Size the reusable transform scratch. Every element is fully overwritten on each
	// use, so no per-call zeroing is required.
	CosModulated.SetNumUninitialized(FFTSize);
	SinModulated.SetNumUninitialized(FFTSize);
	SpecCos.SetNumUninitialized(FFTSize + 2);
	SpecSin.SetNumUninitialized(FFTSize + 2);
	ZFull.SetNumUninitialized(FFTSize * 2);
	SpecP.SetNumUninitialized(FFTSize + 2);
	SpecQ.SetNumUninitialized(FFTSize + 2);
	TimP.SetNumUninitialized(FFTSize);
	TimQ.SetNumUninitialized(FFTSize);

	return true;
}

void FModifiedRealFFT::ForwardRealToComplex(const float* InReal, float* OutComplex)
{
	check(FFT.IsValid());

	// Modified DFT: X_mod[k] = sum_n x[n] * exp(-j*2pi*(k+0.5)*n/N)
	//             = sum_n (x[n] * exp(-j*pi*n/N)) * exp(-j*2pi*k*n/N)
	//             = StandardFFT(x[n] * exp(-j*pi*n/N))[k]
	//
	// Since x[n] is real and the modulation is complex, the modulated signal is complex.
	// We compute this via two real FFTs using linearity:
	//   y_cos[n] = x[n] * cos(pi*n/N)
	//   y_sin[n] = x[n] * (-sin(pi*n/N))
	//   X_mod[k] = FFT(y_cos)[k] + j * FFT(y_sin)[k]

	const int32 NumBins = FFTSize / 2;

	for (int32 n = 0; n < FFTSize; ++n)
	{
		CosModulated[n] = InReal[n] * PreRotation[2 * n];      // x * cos(-pi*n/N)
		SinModulated[n] = InReal[n] * PreRotation[2 * n + 1];  // x * sin(-pi*n/N) = x * (-sin(pi*n/N))
	}

	FFT->ForwardRealToComplex(CosModulated.GetData(), SpecCos.GetData());
	FFT->ForwardRealToComplex(SinModulated.GetData(), SpecSin.GetData());

	// Combine: X_mod[k] = SpecCos[k] + j * SpecSin[k]
	// = (ReCos + j*ImCos) + j*(ReSin + j*ImSin)
	// = (ReCos - ImSin) + j*(ImCos + ReSin)
	for (int32 k = 0; k < NumBins; ++k)
	{
		OutComplex[2 * k]     = SpecCos[2 * k] - SpecSin[2 * k + 1];
		OutComplex[2 * k + 1] = SpecCos[2 * k + 1] + SpecSin[2 * k];
	}
}

void FModifiedRealFFT::InverseComplexToReal(const float* InComplex, float* OutReal)
{
	check(FFT.IsValid());

	// Inverse: recover x[n] from X_mod[k].
	//
	// y[n] = ComplexIFFT(X_mod)[n], then x[n] = Re(y[n] * exp(+j*pi*n/N))
	//
	// To compute the complex IFFT using two real IFFTs:
	// 1. Build the full N-point spectrum Z[k] from our N/2 modified bins
	//    using symmetry Z[N-1-k] = conj(Z[k]) (real-signal property of modified FFT)
	// 2. Decompose Z[k] into two conjugate-symmetric sequences P[k] and Q[k]
	//    such that y[n] = IFFT_real(P)[n] + j * IFFT_real(Q)[n]
	// 3. Demodulate: x[n] = Re(y[n] * exp(+j*pi*n/N))

	const int32 NumBins = FFTSize / 2;

	// Build the full N-point complex spectrum. Every element below is written before it
	// is read, so the reused scratch needs no clearing.
	for (int32 k = 0; k < NumBins; ++k)
	{
		ZFull[2 * k] = InComplex[2 * k];
		ZFull[2 * k + 1] = InComplex[2 * k + 1];
	}
	for (int32 k = NumBins; k < FFTSize; ++k)
	{
		const int32 Mirror = FFTSize - 1 - k;
		ZFull[2 * k] = InComplex[2 * Mirror];
		ZFull[2 * k + 1] = -InComplex[2 * Mirror + 1]; // conjugate
	}

	// Decompose into P and Q (conjugate-symmetric sequences)
	// P[k] = (Z[k] + conj(Z[N-k])) / 2
	// Q[k] = (Z[k] - conj(Z[N-k])) / (2j) = (Im(diff)/2, -Re(diff)/2)

	// k=0: Z[N-0] = Z[0] (periodic)
	SpecP[0] = ZFull[0];
	SpecP[1] = 0.0f;
	SpecQ[0] = ZFull[1];
	SpecQ[1] = 0.0f;

	for (int32 k = 1; k < NumBins; ++k)
	{
		const int32 Nk = FFTSize - k;
		const float ZkR = ZFull[2 * k];
		const float ZkI = ZFull[2 * k + 1];
		const float CZnkR = ZFull[2 * Nk];        // Re(conj(Z[N-k])) = Re(Z[N-k])
		const float CZnkI = -ZFull[2 * Nk + 1];   // Im(conj(Z[N-k])) = -Im(Z[N-k])

		SpecP[2 * k]     = (ZkR + CZnkR) * 0.5f;
		SpecP[2 * k + 1] = (ZkI + CZnkI) * 0.5f;

		const float DiffR = ZkR - CZnkR;
		const float DiffI = ZkI - CZnkI;
		SpecQ[2 * k]     = DiffI * 0.5f;
		SpecQ[2 * k + 1] = -DiffR * 0.5f;
	}

	// k=N/2
	SpecP[2 * NumBins]     = ZFull[2 * NumBins];
	SpecP[2 * NumBins + 1] = 0.0f;
	SpecQ[2 * NumBins]     = ZFull[2 * NumBins + 1];
	SpecQ[2 * NumBins + 1] = 0.0f;

	// Real IFFT of P and Q
	FFT->InverseComplexToReal(SpecP.GetData(), TimP.GetData());
	FFT->InverseComplexToReal(SpecQ.GetData(), TimQ.GetData());

	// y[n] = TimP[n] + j*TimQ[n]
	// x[n] = Re(y[n] * exp(+j*pi*n/N)) = TimP[n]*cos(pi*n/N) - TimQ[n]*sin(pi*n/N)
	for (int32 n = 0; n < FFTSize; ++n)
	{
		const float CosVal = PreRotation[2 * n];       // cos(-pi*n/N) = cos(pi*n/N)
		const float SinVal = -PreRotation[2 * n + 1];  // sin(pi*n/N) = -sin(-pi*n/N)
		OutReal[n] = TimP[n] * CosVal - TimQ[n] * SinVal;
	}
}

} // namespace Audio
