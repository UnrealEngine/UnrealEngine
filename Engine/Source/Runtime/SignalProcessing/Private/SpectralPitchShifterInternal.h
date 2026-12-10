// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"

namespace Audio::SpectralPitchShifterPrivate
{
FORCEINLINE void ComplexMultiply(
	float AR, float AI, float BR, float BI,
	float& OutR, float& OutI)
{
	OutR = AR * BR - AI * BI;
	OutI = AR * BI + AI * BR;
}

FORCEINLINE void ComplexMultiplyConj(
	float AR, float AI, float BR, float BI,
	float& OutR, float& OutI)
{
	// A * conj(B) = (AR*BR + AI*BI) + i(AI*BR - AR*BI)
	OutR = AR * BR + AI * BI;
	OutI = AI * BR - AR * BI;
}

/** Read a single complex bin from a modified-FFT spectrum.
 *  Modified FFT bins are at freq (b+0.5)/FFTSize, so the conjugate symmetry
 *  for negative indices is: X[-(b+0.5)] = conj(X[b+0.5]), i.e. index -1 maps
 *  to conj(bin 0), index -2 maps to conj(bin 1), etc. */
inline void ReadBin(
	const float* Spectrum, int32 NumBins, int32 Idx,
	float& R, float& I)
{
	if (Idx >= 0 && Idx < NumBins)
	{
		R = Spectrum[2 * Idx];
		I = Spectrum[2 * Idx + 1];
	}
	else if (Idx < 0 && (-1 - Idx) < NumBins)
	{
		const int32 MirrorIdx = -1 - Idx;
		R = Spectrum[2 * MirrorIdx];
		I = -Spectrum[2 * MirrorIdx + 1];
	}
	else
	{
		R = 0.0f;
		I = 0.0f;
	}
}

/** Interpolate a complex bin from a spectrum at a fractional index. */
inline void GetBin(
	const float* Spectrum, int32 NumBins,
	float Index,
	float& OutR, float& OutI)
{
	const int32 IndexFloor = FMath::FloorToInt32(Index);
	const float Frac = Index - static_cast<float>(IndexFloor);

	float LowR, LowI, HighR, HighI;
	ReadBin(Spectrum, NumBins, IndexFloor, LowR, LowI);
	ReadBin(Spectrum, NumBins, IndexFloor + 1, HighR, HighI);

	OutR = LowR + (HighR - LowR) * Frac;
	OutI = LowI + (HighI - LowI) * Frac;
}

/** Get energy (magnitude squared) at a fractional bin index, interpolated. */
inline float GetEnergy(const float* Spectrum, int32 NumBins, float Index)
{
	const int32 IndexFloor = FMath::FloorToInt32(Index);
	const float Frac = Index - static_cast<float>(IndexFloor);

	auto ReadEnergyAtBin = [Spectrum, NumBins](int32 Idx) -> float
	{
		float R, I;
		ReadBin(Spectrum, NumBins, Idx, R, I);
		return R * R + I * I;
	};

	const float LowE = ReadEnergyAtBin(IndexFloor);
	const float HighE = ReadEnergyAtBin(IndexFloor + 1);
	return LowE + (HighE - LowE) * Frac;
}

/** Build a complex value with the given energy along a phase direction.
 *  Normalizes the phase vector to unit length, then scales by sqrt(energy).
 *  If the phase direction is degenerate (zero length), falls back to the
 *  supplied input phase. */
inline void GenerateComplex(
	float Energy,
	float PhaseR, float PhaseI,
	float FallbackR, float FallbackI,
	float& OutR, float& OutI)
{
	float PhaseNorm = PhaseR * PhaseR + PhaseI * PhaseI;
	if (PhaseNorm <= 0.0f)
	{
		PhaseR = FallbackR;
		PhaseI = FallbackI;
		PhaseNorm = PhaseR * PhaseR + PhaseI * PhaseI;
	}

	if (PhaseNorm > 0.0f)
	{
		const float Scale = FMath::Sqrt(Energy / PhaseNorm);
		OutR = PhaseR * Scale;
		OutI = PhaseI * Scale;
	}
	else
	{
		OutR = 0.0f;
		OutI = 0.0f;
	}
}

/** Scale the angle of a complex rotation by a multiplier. */
inline void ScaleAngle(
	float InR, float InI, float Multiplier,
	float& OutR, float& OutI)
{
	const float Mag = FMath::Sqrt(InR * InR + InI * InI);
	const float Phase = FMath::Atan2(InI, InR) * Multiplier;
	OutR = Mag * FMath::Cos(Phase);
	OutI = Mag * FMath::Sin(Phase);
}

/** Precompute time-shift rotation table. */
inline void ComputeTimeShiftRotations(
	TArray<float>& OutRotations, int32 NumBins, int32 FFTSize, float ShiftSamples)
{
	OutRotations.SetNumUninitialized(NumBins * 2);
	for (int32 b = 0; b < NumBins; ++b)
	{
		const float Phase = -UE_TWO_PI * (static_cast<float>(b) + 0.5f) * ShiftSamples / static_cast<float>(FFTSize);
		OutRotations[2 * b]     = FMath::Cos(Phase);
		OutRotations[2 * b + 1] = FMath::Sin(Phase);
	}
}

inline int32 GetLongVerticalStep(int32 FFTSize, int32 HopSize)
{
	return FMath::RoundToInt32(static_cast<float>(FFTSize) / HopSize);
}

struct FFundamentalPeakEstimate
{
	int32 Bins = 0;
	float PeakEnergy = 0.0f;
};

/** Rough fundamental in bins from the three strongest local energy maxima. Bin 0 is never a peak.
 *  Reduces the strongest peak by its spacing to each harmonic-looking neighbour and keeps the smallest result.
 *  A peak within a quarter spacing of a multiple yields the spacing, otherwise the remainder.
 *  Returns Bins 0 and PeakEnergy 0 when Energy has no local maximum. */
inline FFundamentalPeakEstimate EstimateFundamentalPeak(TConstArrayView<float> Energy)
{
	const int32 NumBins = Energy.Num();

	// Three highest local maxima, ascending: index 2 is the strongest.
	int32 Peaks[3] = { 0, 0, 0 };
	float PeakEnergies[3] = { 0.0f, 0.0f, 0.0f };
	for (int32 b = 1; b < NumBins - 1; ++b)
	{
		const float E = Energy[b];
		if (E < Energy[b - 1] || E <= Energy[b + 1] || E <= PeakEnergies[0])
		{
			continue;
		}
		int32 Slot = 0;
		while (Slot < 2 && E > PeakEnergies[Slot + 1])
		{
			Peaks[Slot] = Peaks[Slot + 1];
			PeakEnergies[Slot] = PeakEnergies[Slot + 1];
			++Slot;
		}
		Peaks[Slot] = b;
		PeakEnergies[Slot] = E;
	}

	const int32 Strongest = Peaks[2];
	auto ReduceBySpacing = [Strongest](int32 OtherPeak) -> int32
	{
		const int32 Spacing = FMath::Abs(Strongest - OtherPeak);
		if (Spacing > Strongest / 8 && Spacing < Strongest * 7 / 8)
		{
			const int32 Remainder = Strongest % Spacing;
			const bool bNearMultiple = 4 * Remainder < Spacing || 4 * Remainder > 3 * Spacing;
			return bNearMultiple ? Spacing : Remainder;
		}
		return Strongest;
	};
	int32 PeakEstimate = Strongest;
	if (PeakEnergies[1] > PeakEnergies[2] * 0.1f)
	{
		PeakEstimate = ReduceBySpacing(Peaks[1]);
		if (PeakEnergies[0] > PeakEnergies[2] * 0.01f)
		{
			PeakEstimate = FMath::Min(PeakEstimate, ReduceBySpacing(Peaks[0]));
		}
	}

	return { PeakEstimate, PeakEnergies[2] };
}

} // namespace Audio::SpectralPitchShifterPrivate
