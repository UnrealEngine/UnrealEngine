// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AmbisonicDecodeCache.h"

#include "Containers/Map.h"
#include "ChannelAgnostic/AmbisonicDecode.h"
#include "DSP/SphericalHarmonicCalculator.h"
#include "HAL/CriticalSection.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"

namespace Audio::ChannelAgnosticTranscoder
{
	FVector2f GetAmbiXDirection(const FDiscreteChannelTypeFamily::FSpeaker& InSpeaker)
	{
		return { FMath::DegreesToRadians(-InSpeaker.AzimuthDegrees), FMath::DegreesToRadians(InSpeaker.ElevationDegrees) };
	}

	// Speakers the panner leaves out (LFE, reserved) keep a zero row, and the decoder is solved without them.
	static TArray<TArray<float>> ComputeDecodeGains(const int32 InOrder, const FDiscreteChannelTypeFamily& InLayout)
	{
		const int32 NumAmbisonicChannels = FSoundfieldChannelTypeFamily::OrderToNumChannels(InOrder);
		const TArray<FDiscreteChannelTypeFamily::FSpeaker>& Speakers = InLayout.GetSpeakerOrder();

		TArray<TArray<float>> Gains;
		Gains.SetNum(InLayout.NumChannels());
		TArray<int32, TInlineAllocator<16>> DecodedSpeakers;
		TArray<FVector2f, TInlineAllocator<16>> Directions;
		for (int32 i = 0; i < InLayout.NumChannels(); ++i)
		{
			Gains[i].SetNumZeroed(NumAmbisonicChannels);
			if (Speakers[i].IsPanTarget())
			{
				DecodedSpeakers.Add(i);
				Directions.Add(GetAmbiXDirection(Speakers[i]));
			}
		}

		TArray<float> DecodeMatrix;
		DecodeMatrix.SetNumUninitialized(DecodedSpeakers.Num() * NumAmbisonicChannels);
		ComputeAmbiXModeMatchingDecodeGains(InOrder, Directions, DecodeMatrix);

		for (int32 j = 0; j < DecodedSpeakers.Num(); ++j)
		{
			FMemory::Memcpy(Gains[DecodedSpeakers[j]].GetData(), DecodeMatrix.GetData() + j * NumAmbisonicChannels, sizeof(float) * NumAmbisonicChannels);
		}

		return Gains;
	}

	// Keyed on speaker directions and which speakers decode, not the family: a schema can be reloaded with moved speakers under the same name.
	struct FDecodeCacheKey
	{
		int32 Order = 0;
		TArray<FDiscreteChannelTypeFamily::FSpeaker> Speakers;

		// Bitwise, to agree with GetTypeHash(float): -0 and 0 are separate keys, and a NaN key still finds itself.
		static bool IsBitwiseEqual(const float InA, const float InB)
		{
			return FMemory::Memcmp(&InA, &InB, sizeof(float)) == 0;
		}

		bool operator==(const FDecodeCacheKey& InOther) const
		{
			if (Order != InOther.Order || Speakers.Num() != InOther.Speakers.Num())
			{
				return false;
			}
			for (int32 i = 0; i < Speakers.Num(); ++i)
			{
				const FDiscreteChannelTypeFamily::FSpeaker& A = Speakers[i];
				const FDiscreteChannelTypeFamily::FSpeaker& B = InOther.Speakers[i];
				if (A.ID != B.ID || !IsBitwiseEqual(A.AzimuthDegrees, B.AzimuthDegrees) || !IsBitwiseEqual(A.ElevationDegrees, B.ElevationDegrees)
					|| A.IsPanTarget() != B.IsPanTarget())
				{
					return false;
				}
			}
			return true;
		}

		friend uint32 GetTypeHash(const FDecodeCacheKey& InKey)
		{
			uint32 Hash = ::GetTypeHash(InKey.Order);
			for (const FDiscreteChannelTypeFamily::FSpeaker& Speaker : InKey.Speakers)
			{
				Hash = HashCombineFast(Hash, GetTypeHash(Speaker.ID));
				Hash = HashCombineFast(Hash, ::GetTypeHash(Speaker.AzimuthDegrees));
				Hash = HashCombineFast(Hash, ::GetTypeHash(Speaker.ElevationDegrees));
				Hash = HashCombineFast(Hash, ::GetTypeHash(Speaker.IsPanTarget()));
			}
			return Hash;
		}
	};

	TArray<TArray<float>> GetAmbisonicDecodeGains(const int32 InOrder, const FDiscreteChannelTypeFamily& InLayout)
	{
		static FCriticalSection CacheLock;
		static TMap<FDecodeCacheKey, TArray<TArray<float>>> Cache;

		FDecodeCacheKey Key{ InOrder, InLayout.GetSpeakerOrder() };
		{
			FScopeLock Lock(&CacheLock);
			if (const TArray<TArray<float>>* Found = Cache.Find(Key))
			{
				return *Found;
			}
		}

		// Solved unlocked so a miss doesn't stall other resolves. Racing misses on one key both solve; the first insert wins.
		TArray<TArray<float>> Gains = ComputeDecodeGains(InOrder, InLayout);

		FScopeLock Lock(&CacheLock);
		return Cache.FindOrAdd(MoveTemp(Key), MoveTemp(Gains));
	}
}
