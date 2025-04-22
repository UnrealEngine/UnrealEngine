// Copyright Epic Games, Inc. All Rights Reserved.

#include "DSP/MultiMono.h"
#include "DSP/FloatArrayMath.h"

namespace Audio
{
	void MultiMonoMixUpOrDown(
		TArrayView<const float> InSrc, const TArrayView<float> InDst, const int32 NumFrames, TArrayView<const float> MixGains,
			const int32 NumSrcChannels, const int32 NumDstChannels)
	{
		MultiMonoMixUpOrDown(
			MakeMultiMonoPointersFromView(InSrc, NumFrames, NumSrcChannels),
			MakeMultiMonoPointersFromView(InDst, NumFrames, NumDstChannels),
			NumFrames, 
			MixGains);
	}

	static void MixMono(TArrayView<const float> InSrc, TArrayView<float> InDst, const float InGain)
	{
		const float* Src = InSrc.GetData();
		float* Dst = InDst.GetData();
		const int32 Num = InSrc.Num();
		for (int32 i = 0; i < Num; i++,Src++,Dst++)
		{
			*Dst += *Src * InGain;
		}
	}

	void MultiMonoMixUpOrDown(TArrayView<const float*> InSrc, TArrayView<float*> InDst, const int32 NumFrames,TArrayView<const float> MixGains)
	{
		const int32 NumSrcChannels = InSrc.Num();
		const int32 NumDstChannels = InDst.Num();
		checkSlow(NumFrames > 0);
		checkSlow(MixGains.Num() == NumSrcChannels * NumDstChannels);
		
		for (int32 DstCh = 0; DstCh < NumDstChannels; ++DstCh)
		{
			for (int32 SrcCh = 0; SrcCh < NumSrcChannels; ++SrcCh)
			{
				if (const float ChannelGain = MixGains[DstCh + (SrcCh * NumDstChannels)]; !FMath::IsNearlyZero(ChannelGain))
				{
					MixMono(
					MakeArrayView(InSrc[SrcCh], NumFrames),
					MakeArrayView(InDst[DstCh], NumFrames),
						ChannelGain);
					
					/*
					ArrayMixIn(
						MakeArrayView(InSrc[SrcCh], NumFrames),
						MakeArrayView(InDst[DstCh], NumFrames),
						ChannelGain);
						*/
				}
			}
		}	
	}
}
