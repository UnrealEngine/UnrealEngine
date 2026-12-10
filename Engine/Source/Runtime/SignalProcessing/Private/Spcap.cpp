// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/Spcap.h"

#include "Math/UnrealMathUtility.h"

// SPCAP shares the spherical->cartesian convention and the ground-plane (2D) projection with
// FVBap2D (see Vbap.cpp for the coordinate-frame diagram): forward maps to (0,-1), and the source
// and speakers are solved in the same internal frame, so the absolute orientation cancels out.

namespace Audio
{
	namespace SpcapPrivate
	{
		// Cosine weight between two unit directions, paper eqn (1)/(2): 0.5 * (1 + cos(angle)).
		// Both inputs are unit length so cos(angle) is just their dot product. Result is in [0, 1].
		static float CosineWeight(const FVector2f& A, const FVector2f& B)
		{
			return 0.5f * (1.0f + FVector2f::DotProduct(A, B));
		}
	}

	FSpcap2D::FSpcap2D(const TArray<FSpeaker>& InSpeakers, const float InTightness)
		: Tightness(FMath::Max(0.0f, InTightness))
	{
		Build(InSpeakers);
	}

	void FSpcap2D::Build(const TArray<FSpeaker>& InSpeakers)
	{
		// Keep only ground-plane speakers (no height component), matching the 2D VBAP path.
		Entries.Reset();
		for (const FSpeaker& Speaker : InSpeakers)
		{
			if (!FMath::IsNearlyZero(Speaker.ElevationDegrees))
			{
				continue;
			}

			const FVector3f Dir3D = SphericalToUnitCartesian(Speaker.AzimuthDegrees, 0.0f);
			FVector2f Dir2D(Dir3D.X, Dir3D.Y);
			Dir2D.Normalize();
			Entries.Add({ Speaker, Dir2D, /* Beta */ 1.0f });
		}

		// Precompute each speaker's effective speaker count (beta, paper eqn 2). This is geometry
		// only (independent of the source), so it is computed once. The self term contributes 1, so
		// beta is always >= 1.
		for (FEntry& Entry : Entries)
		{
			float Beta = 0.0f;
			for (const FEntry& Other : Entries)
			{
				Beta += SpcapPrivate::CosineWeight(Entry.Dir, Other.Dir);
			}
			Entry.Beta = Beta;
		}
	}

	bool FSpcap2D::ComputeGains(const FInputParams& InParams, FOutputParams& OutResults) const
	{
		OutResults.Reset();

		if (Entries.Num() == 0)
		{
			return false;
		}

		// SPCAP has global support, so no azimuth mirroring is needed: a rear source naturally
		// fades onto the front speakers via the cosine weighting. Elevation is ignored (2D ring).
		const float AzimuthClamped = FMath::Clamp(InParams.AzimuthDegrees, -180.0f, 180.0f);
		const FVector3f SourceDir3D = SphericalToUnitCartesian(AzimuthClamped, 0.0f);
		FVector2f P(SourceDir3D.X, SourceDir3D.Y);
		P = P.GetSafeNormal();

		// First pass: normalized cosine pan values Gi = Pi / beta_i (paper eqns 1, 3, 9).
		TArray<float, TInlineAllocator<16>> Gains;
		Gains.Reserve(Entries.Num());
		float PowerEmitted = 0.0f;	// Pe = sum(Gi^2), paper eqn (4).
		for (const FEntry& Entry : Entries)
		{
			const float Weight = SpcapPrivate::CosineWeight(P, Entry.Dir);	// [0, 1]
			const float Pan = (Tightness == 1.0f) ? Weight : FMath::Pow(Weight, Tightness);
			const float Gain = Pan / Entry.Beta;
			Gains.Add(Gain);
			PowerEmitted += Gain * Gain;
		}

		// Degenerate guard: Pe only collapses to ~0 when every speaker is diametrically opposite the
		// source (e.g. a single speaker with the source directly behind it). Put full gain on the
		// nearest speaker so we never emit NaNs.
		if (PowerEmitted < UE_KINDA_SMALL_NUMBER)
		{
			int32 NearestIndex = 0;
			float NearestDot = -2.0f;
			for (int32 i = 0; i < Entries.Num(); ++i)
			{
				const float Dot = FVector2f::DotProduct(P, Entries[i].Dir);
				if (Dot > NearestDot)
				{
					NearestDot = Dot;
					NearestIndex = i;
				}
			}
			const FEntry& Nearest = Entries[NearestIndex];
			OutResults.Results.Emplace(Nearest.Speaker.ChannelID, Nearest.Speaker.ChannelIndex, 1.0f);
			return true;
		}

		// Second pass: renormalize to unit power. Ai = Gi / sqrt(Pe) == sqrt(L * Ri) with L = 1
		// (paper eqns 6-8), guaranteeing sum(Ai^2) == 1 for every source direction.
		const float InvNorm = FMath::InvSqrt(PowerEmitted);
		for (int32 i = 0; i < Entries.Num(); ++i)
		{
			const float Amplitude = Gains[i] * InvNorm;

			// Drop negligible contributions (e.g. the speaker opposite the source); they don't
			// meaningfully affect the unit-power sum and keep the result set compact.
			if (Amplitude > UE_KINDA_SMALL_NUMBER)
			{
				const FEntry& Entry = Entries[i];
				OutResults.Results.Emplace(Entry.Speaker.ChannelID, Entry.Speaker.ChannelIndex, Amplitude);
			}
		}

		// Stabilize results by always sorting on Channel ID (matches FVBap2D).
		OutResults.Results.Sort([](const FPanResult& A, const FPanResult& B)
		{
			return A.ChannelID.FastLess(B.ChannelID);
		});

		return true;
	}
}
