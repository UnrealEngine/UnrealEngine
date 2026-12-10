// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DSP/Vbap.h" // For IDiscretePanner.
#include "Math/Vector2D.h"

namespace Audio
{
	// Speaker-Placement Correction Amplitude Panning (SPCAP).
	//
	// Sadek & Kyriakakis, "A Novel Multichannel Panning Method for Standard and Arbitrary
	// Loudspeaker Configurations", AES 117th Convention, 2004.
	//
	// Unlike pair-wise VBAP (see FVBap2D), SPCAP pans a source across ALL loudspeakers at once
	// (global support) and guarantees constant total power (sum of squared gains == 1) for every
	// source direction. It does this in two passes:
	//   1. Cosine-weighted pan values normalized by each speaker's "effective speaker count" (beta).
	//   2. Renormalization of the gain vector to unit power.
	// Because cost is O(num speakers) and independent of source width, it also gives cheap spread
	// control via the Tightness exponent (alpha in the paper, eqn 9).
	//
	// This is the 2D (horizontal-ring) form; the source elevation is ignored and height speakers
	// are filtered out, matching FVBap2D.
	class FSpcap2D final : public IDiscretePanner
	{
	public:
		// Tightness is the cosine exponent (alpha). 1.0 is the base cosine law; larger values make
		// the source tighter (narrower) and smaller values wider. Must be >= 0.
		SIGNALPROCESSING_API explicit FSpcap2D(const TArray<FSpeaker>& InSpeakers, float InTightness = 1.0f);
		virtual ~FSpcap2D() override = default;

		virtual bool ComputeGains(const FInputParams& InParams, FOutputParams& OutResults) const override;

	private:
		struct FEntry
		{
			FSpeaker Speaker;
			FVector2f Dir;			// Unit direction on the horizontal ring.
			float Beta = 1.0f;		// Effective number of speakers (paper eqn 2), geometry-only.
		};
		TArray<FEntry> Entries;
		float Tightness = 1.0f;

		void Build(const TArray<FSpeaker>& InSpeakers);
	};
}
