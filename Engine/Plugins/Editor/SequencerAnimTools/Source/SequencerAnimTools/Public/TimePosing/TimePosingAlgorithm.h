// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Channels/MovieSceneChannelData.h"
#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/FrameNumber.h"
#include "Misc/FrameTime.h"
#include "Misc/Optional.h"
#include "TimePosing/TimePosingData.h"

namespace UE::AIE::TimePosing::Private
{
	/**
	 * Ensure each of the four anchors (FarLeft, MiddleLeft, MiddleRight, FarRight) carries a key on
	 * InChannel, adding one at the channel's current (pre-delta) evaluated value wherever a key is
	 * missing. Frames that already have a key keep their authored value.
	 *
	 * Every missing anchor is sampled up front, before any key is inserted, because inserting a key
	 * changes what Evaluate returns at nearby frames (the new key joins the interpolated span, and its
	 * tangents aren't solved until the later AutoSetTangents) - sampling first keeps every anchor value
	 * read from the same original curve. Each inserted key also copies the interpolation/tangent mode of
	 * the key that owns the segment it lands in, so a linear or stepped channel isn't silently smoothed
	 * where the pose is sealed. Callers run ApplyTimePosingDelta immediately afterwards, which folds the
	 * weighted pose delta into these keys (the far anchors sit at weight 0 and stay pinned to the
	 * pre-delta value, sealing the pose inside the falloff range; the middles receive the full delta)
	 * and re-solves tangents via AutoSetTangents.
	 *
	 * UpdateOrAddKey is used for the insert so the collapsed-middle case (MiddleLeft == MiddleRight)
	 * updates the shared key rather than duplicating it.
	 */
	template<typename ChannelType>
	void EnsureBoundaryKeys(ChannelType* InChannel, const UTimePosingData& InData)
	{
		using ChannelValueType = typename ChannelType::ChannelValueType;
		using CurveValueType = typename ChannelType::CurveValueType;

		if (!InChannel)
		{
			return;
		}

		const EAnchor Anchors[] = { EAnchor::FarLeft, EAnchor::MiddleLeft, EAnchor::MiddleRight, EAnchor::FarRight };
		constexpr int32 NumAnchors = UE_ARRAY_COUNT(Anchors);

		FFrameNumber AnchorFrames[NumAnchors];
		ChannelValueType NewValues[NumAnchors];
		bool bNeedsKey[NumAnchors] = {};

		TMovieSceneChannelData<ChannelValueType> ChannelData = InChannel->GetData();
		TArrayView<const FFrameNumber> Times = ChannelData.GetTimes();
		TArrayView<const ChannelValueType> Values = ChannelData.GetValues();

		// Pass 1: sample every anchor that lacks a key from the original curve. No inserts yet.
		for (int32 Index = 0; Index < NumAnchors; ++Index)
		{
			AnchorFrames[Index] = InData.GetAnchorTime(Anchors[Index]);
			if (ChannelData.FindKey(AnchorFrames[Index]) != INDEX_NONE)
			{
				continue;
			}

			CurveValueType Value{};
			InChannel->Evaluate(FFrameTime(AnchorFrames[Index]), Value);

			ChannelValueType NewValue(Value);

			// Adopt the interpolation/tangent mode of the key that owns the segment this anchor lands
			// in - the nearest key before it (Times is sorted ascending) - so a linear or stepped
			// channel keeps its shape instead of being smoothed by the default cubic/auto.
			int32 PriorKey = INDEX_NONE;
			for (int32 K = 0; K < Times.Num() && Times[K] < AnchorFrames[Index]; ++K)
			{
				PriorKey = K;
			}
			if (PriorKey != INDEX_NONE)
			{
				NewValue.InterpMode = Values[PriorKey].InterpMode;
				NewValue.TangentMode = Values[PriorKey].TangentMode;
			}

			NewValues[Index] = NewValue;
			bNeedsKey[Index] = true;
		}

		// Pass 2: insert the sampled keys.
		for (int32 Index = 0; Index < NumAnchors; ++Index)
		{
			if (bNeedsKey[Index])
			{
				ChannelData.UpdateOrAddKey(AnchorFrames[Index], NewValues[Index]);
			}
		}
	}
}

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
	 * When bInSetKeyOnBoundaries is true, each processed channel first has keys added at any of the
	 * four anchors that lacks one (see Private::EnsureBoundaryKeys). Those keys are added before the
	 * delta pass below, so they are weighted and updated in the same loop.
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
		const UTimePosingData& InData,
		bool bInSetKeyOnBoundaries = false)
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

			if (bInSetKeyOnBoundaries)
			{
				// Add any missing anchor keys before sampling Times/Values so the delta pass below
				// weights and folds the pose into them alongside the pre-existing keys.
				Private::EnsureBoundaryKeys(Channel, InData);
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
