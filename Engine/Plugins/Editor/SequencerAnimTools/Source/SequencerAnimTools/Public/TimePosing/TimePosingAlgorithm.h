// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Channels/MovieSceneChannelData.h"
#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/FrameNumber.h"
#include "Misc/Optional.h"
#include "TimePosing/TimePosingData.h"

namespace UE::AIE::TimePosing
{
	/**
	 * Apply Time Posing falloff to a contiguous range of channels.
	 *
	 * For each channel in InChannels[InStartChannelIndex .. InEndChannelIndex] (both inclusive),
	 * iterates the keys whose time falls within [FarLeft, FarRight], computes the falloff weight
	 * at the key's time, multiplies it by InFullDelta, and adds the result to the existing key
	 * value. After all keys on a given channel are updated, AutoSetTangents() is called once on
	 * that channel so auto-tangent keys re-evaluate.
	 *
	 * Keys whose time is outside the range, or at the boundary where ComputeWeight returns unset,
	 * are skipped untouched. If no key on a channel is modified, AutoSetTangents() is not invoked
	 * for that channel.
	 *
	 * The caller is responsible for:
	 *  - Calling Modify() on the owning UMovieSceneSection(s) inside a FScopedTransaction
	 *  - Ensuring the channel pointers in InChannels remain valid for the duration of the call
	 *  - Including the concrete channel header (e.g. Channels/MovieSceneFloatChannel.h) at the
	 *    instantiation site so the template resolves AutoSetTangents() / GetData().
	 *
	 * @tparam ChannelType FMovieSceneFloatChannel or FMovieSceneDoubleChannel (anything that
	 *                     exposes GetData()->GetTimes()/GetValues() and AutoSetTangents()).
	 */
	template<typename ChannelType>
	void ApplyTimePosingDelta(
		TArrayView<ChannelType*> InChannels,
		int32 InStartChannelIndex,
		int32 InEndChannelIndex,
		double InFullDelta,
		const UTimePosingData& InData)
	{
		using ChannelValueType = typename ChannelType::ChannelValueType;   // FMovieSceneFloatValue / FMovieSceneDoubleValue
		using CurveValueType = typename ChannelType::CurveValueType;       // float / double

		const int32 NumChannels = InChannels.Num();
		if (NumChannels == 0 || InFullDelta == 0.0)
		{
			return;
		}

		const int32 StartInclusive = FMath::Max(InStartChannelIndex, 0);
		const int32 EndInclusive = FMath::Min(InEndChannelIndex, NumChannels - 1);

		for (int32 ChannelIdx = StartInclusive; ChannelIdx <= EndInclusive; ++ChannelIdx)
		{
			ChannelType* Channel = InChannels[ChannelIdx];
			if (!Channel)
			{
				continue;
			}

			TMovieSceneChannelData<ChannelValueType> ChannelData = Channel->GetData();
			TArrayView<const FFrameNumber> Times = ChannelData.GetTimes();
			TArrayView<ChannelValueType> Values = ChannelData.GetValues();

			bool bAnyModified = false;
			for (int32 KeyIdx = 0; KeyIdx < Times.Num(); ++KeyIdx)
			{
				const TOptional<double> Weight = InData.ComputeWeight(Times[KeyIdx]);
				if (!Weight.IsSet())
				{
					// Key is at/outside the falloff range; leave it alone.
					continue;
				}

				Values[KeyIdx].Value += static_cast<CurveValueType>(*Weight * InFullDelta);
				bAnyModified = true;
			}

			if (bAnyModified)
			{
				Channel->AutoSetTangents();
			}
		}
	}
}
