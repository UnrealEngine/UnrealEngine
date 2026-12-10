// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChannelAgnostic/AmbisonicDecode.h"

#include "ChannelAgnostic/SymmetricEigenDecomposition.h"
#include "Containers/Array.h"
#include "DSP/SphericalHarmonicCalculator.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"

namespace Audio
{
	void ComputeAmbiXModeMatchingDecodeGains(const int32 Order, TConstArrayView<FVector2f> SpeakerDirections, TArrayView<float> OutGains)
	{
		// Relative to the largest singular value. Lower lets 3.0 at first order decode with gains above 7; higher drops a
		// real direction from ITU 5.1 at second order (0.06).
		constexpr double MinRelativeSingularValue = 0.05;
		constexpr double MinRelativeEigenvalue = MinRelativeSingularValue * MinRelativeSingularValue;

		// Enough for 7.1.4 at seventh order without touching the heap.
		constexpr int32 TypicalNumSpeakers = 12;
		constexpr int32 TypicalNumChannels = 64;

		// Not a check: those compile out in shipping.
		if (!ensureMsgf(Order >= 0 && Order <= FSphericalHarmonicCalculator::MaxAmbiXOrder, TEXT("AmbiX order %d is outside 0..%d"), Order, FSphericalHarmonicCalculator::MaxAmbiXOrder))
		{
			FMemory::Memzero(OutGains.GetData(), OutGains.NumBytes());
			return;
		}
		const int32 K = static_cast<int32>(FSphericalHarmonicCalculator::OrderToNumChannels(Order));
		const int32 L = SpeakerDirections.Num();
		check(OutGains.Num() >= K * L);
		if (L == 0)
		{
			return;
		}

		// Speaker-major: row j is speaker j's AmbiX gains.
		TArray<double, TInlineAllocator<TypicalNumSpeakers * TypicalNumChannels>> Encode;
		Encode.SetNumUninitialized(L * K);
		{
			TArray<float, TInlineAllocator<TypicalNumChannels>> SpeakerGains;
			SpeakerGains.SetNumUninitialized(K);
			for (int32 j = 0; j < L; ++j)
			{
				FSphericalHarmonicCalculator::ComputeAmbiXChannelGains(Order, SpeakerDirections[j].X, SpeakerDirections[j].Y, SpeakerGains);
				for (int32 k = 0; k < K; ++k)
				{
					Encode[j * K + k] = SpeakerGains[k];
				}
			}
		}

		// pinv(E) via the smaller Gram matrix: (E^T E)^+ E^T or E^T (E E^T)^+. Its eigenvalues are E's singular values squared.
		const bool bGramOverSpeakers = K >= L;
		const int32 N = bGramOverSpeakers ? L : K;
		TArray<double, TInlineAllocator<TypicalNumSpeakers * TypicalNumSpeakers>> Gram;
		Gram.SetNumZeroed(N * N);
		for (int32 j = 0; j < L; ++j)
		{
			const double* Speaker = Encode.GetData() + j * K;
			if (bGramOverSpeakers)
			{
				for (int32 Col = j; Col < L; ++Col)
				{
					const double* Other = Encode.GetData() + Col * K;
					double Sum = 0.0;
					for (int32 k = 0; k < K; ++k)
					{
						Sum += Speaker[k] * Other[k];
					}
					Gram[j * N + Col] = Sum;
				}
			}
			else
			{
				for (int32 Row = 0; Row < N; ++Row)
				{
					for (int32 Col = Row; Col < N; ++Col)
					{
						Gram[Row * N + Col] += Speaker[Row] * Speaker[Col];
					}
				}
			}
		}
		for (int32 Row = 0; Row < N; ++Row)
		{
			for (int32 Col = Row + 1; Col < N; ++Col)
			{
				Gram[Col * N + Row] = Gram[Row * N + Col];
			}
		}

		TArray<double, TInlineAllocator<TypicalNumSpeakers * TypicalNumSpeakers>> Eigenvectors;
		Eigenvectors.SetNumUninitialized(N * N);
		JacobiEigenDecompose(Gram, N, Eigenvectors);

		double MaxEigenvalue = 0.0;
		for (int32 i = 0; i < N; ++i)
		{
			MaxEigenvalue = FMath::Max(MaxEigenvalue, Gram[i * N + i]);
		}

		TArray<double, TInlineAllocator<TypicalNumSpeakers * TypicalNumSpeakers>> GramInverse;
		GramInverse.SetNumZeroed(N * N);
		for (int32 e = 0; e < N; ++e)
		{
			const double Eigenvalue = Gram[e * N + e];
			if (Eigenvalue <= MinRelativeEigenvalue * MaxEigenvalue)
			{
				continue;
			}
			const double InverseEigenvalue = 1.0 / Eigenvalue;
			for (int32 Row = 0; Row < N; ++Row)
			{
				const double Scaled = Eigenvectors[Row * N + e] * InverseEigenvalue;
				for (int32 Col = 0; Col < N; ++Col)
				{
					GramInverse[Row * N + Col] += Scaled * Eigenvectors[Col * N + e];
				}
			}
		}

		TArray<double, TInlineAllocator<TypicalNumChannels>> DecodeRow;
		DecodeRow.SetNumUninitialized(K);
		for (int32 j = 0; j < L; ++j)
		{
			if (bGramOverSpeakers)
			{
				// Row j of (E^T E)^+ E^T.
				FMemory::Memzero(DecodeRow.GetData(), sizeof(double) * K);
				for (int32 i = 0; i < L; ++i)
				{
					const double Weight = GramInverse[j * N + i];
					const double* Speaker = Encode.GetData() + i * K;
					for (int32 k = 0; k < K; ++k)
					{
						DecodeRow[k] += Weight * Speaker[k];
					}
				}
			}
			else
			{
				// Row j of E^T (E E^T)^+.
				const double* Speaker = Encode.GetData() + j * K;
				for (int32 k = 0; k < K; ++k)
				{
					double Sum = 0.0;
					for (int32 i = 0; i < K; ++i)
					{
						Sum += Speaker[i] * GramInverse[i * N + k];
					}
					DecodeRow[k] = Sum;
				}
			}

			for (int32 k = 0; k < K; ++k)
			{
				OutGains[j * K + k] = static_cast<float>(DecodeRow[k]);
			}
		}
	}
}
