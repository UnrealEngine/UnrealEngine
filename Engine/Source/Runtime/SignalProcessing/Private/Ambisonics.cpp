// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/Ambisonics.h"
#include "DSP/FloatArrayMath.h"

namespace Audio
{
void EncodeMonoAmbisonicMixIn(
	TArrayView<const float> Src, TArrayView<float*> Dst, TArrayView<const float> AmbisonicGains)
{
	checkSlow(Dst.Num() == AmbisonicGains.Num());

	// An absent source encodes to nothing, so there is nothing to mix in.
	if (Src.IsEmpty())
	{
		return;
	}

	const int32 NumFrames = Src.Num();
	const int32 NumAmbisonicChannels = AmbisonicGains.Num();
	const float* Gains = AmbisonicGains.GetData();
	float** DstChannels = Dst.GetData();
			
	for (int32 ChannelIndex = 0; ChannelIndex < NumAmbisonicChannels; ++ChannelIndex)
	{
		ArrayMixIn(Src, MakeArrayView(DstChannels[ChannelIndex], NumFrames), Gains[ChannelIndex]);
	}
}
void DecodeMonoAmbisonicMixIn(
	TArrayView<const float*> Src, TArrayView<float> Dst, TArrayView<const float> AmbisonicGains)
{
	checkSlow(Src.Num() == AmbisonicGains.Num());
			
	const int32 NumFrames = Dst.Num();
	const int32 NumAmbisonicChannels = Src.Num();
	const float* Gains = AmbisonicGains.GetData();
	const float** SrcChannels = Src.GetData();

	for (int32 ChannelIndex = 0; ChannelIndex < NumAmbisonicChannels; ++ChannelIndex)
	{
		ArrayMixIn(MakeArrayView(SrcChannels[ChannelIndex], NumFrames), Dst, Gains[ChannelIndex]);
	}
}

void DecodeMonoAmbisonicSparseMixIn(
	TArrayView<const TArrayView<const float>> Src, TArrayView<float> Dst, TArrayView<const float> AmbisonicGains)
{
	checkSlow(Src.Num() == AmbisonicGains.Num());

	for (int32 ChannelIndex = 0; ChannelIndex < Src.Num(); ++ChannelIndex)
	{
		// Absent contributes nothing. Skipping it is the whole difference from the dense form, which
		// needs a block of zeros to read instead.
		if (!Src[ChannelIndex].IsEmpty())
		{
			ArrayMixIn(Src[ChannelIndex], Dst, AmbisonicGains[ChannelIndex]);
		}
	}
}
}
