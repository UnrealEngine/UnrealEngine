// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneInterpolatingPointsDrawTask.h"

#include "Cache/MovieSceneCachedCurve.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Channels/MovieScenePiecewiseCurve.h"

namespace UE::MovieSceneTools
{
	template struct FMovieSceneInterpolatingPointsDrawTask<FMovieSceneFloatChannel>;
	template struct FMovieSceneInterpolatingPointsDrawTask<FMovieSceneDoubleChannel>;

	template <typename ChannelType>
	FMovieSceneInterpolatingPointsDrawTask<ChannelType>::FMovieSceneInterpolatingPointsDrawTask(
		const TSharedRef<FMovieSceneCachedCurve<ChannelType>>& CachedCurve,
		const ChannelType& MovieSceneChannel,
		const bool bInteractive,
		const TFunction<void(TArray<FVector2D>, TArray<int32>)>& InCallback)
		: Callback(InCallback)
		, ScreenSpace(CachedCurve->GetScreenSpace())
		, TickResolution(CachedCurve->GetTickResolution())
		, TimeThreshold(CachedCurve->GetTimeThreshold())
		, ValueThreshold(CachedCurve->GetValueThreshold())
		, PiecewiseCurve(CachedCurve->GetPiecewiseCurve())
	{
		const TArray<const FFrameNumber>& Times = CachedCurve->GetTimes();
		const TArray<const ChannelValueType>& Values = CachedCurve->GetValues();
		if (!ensureMsgf(Times.Num() > 1, TEXT("Curve paint tasks should only be created for curves with more than one key")))
		{
			SetFlags(ECurvePainterTaskStateFlags::Completed);
			return;
		}

		// Remember key points
		KeyPoints.Reserve(Times.Num());
		for (int32 DataIndex = 0; DataIndex < Times.Num(); DataIndex++)
		{
			KeyPoints.Emplace(Times[DataIndex] / TickResolution, double(Values[DataIndex].Value));
		}
		InterpolatingPoints = KeyPoints;

		// Process the visible part synchronous if interactive
		if (bInteractive)
		{		
			DrawVisibleCurvePointsSynchronous(CachedCurve, MovieSceneChannel);
			InvokeCallback();

			SetFlags(ECurvePainterTaskStateFlags::Interactive);
		}
	}

	template <typename ChannelType>
	void FMovieSceneInterpolatingPointsDrawTask<ChannelType>::RefineFullRangeInterpolatingPoints()
	{
		// Make sure there's no concurrency
		check(!bWorking);
		bWorking = true;

		const int32 OldSize = InterpolatingPoints.Num();

		if (HasAnyFlags(ECurvePainterTaskStateFlags::Interactive))
		{
			RefineFullRangeInterpolatingPointsInternal(ECurvePainterInterpolationRange::StartToInteractive);
			RefineFullRangeInterpolatingPointsInternal(ECurvePainterInterpolationRange::InteractiveToEnd);
		}
		else
		{
			RefineFullRangeInterpolatingPointsInternal(ECurvePainterInterpolationRange::FullRange);
		}

		const int32 NewSize = InterpolatingPoints.Num();
		if (OldSize == NewSize)
		{
			// Remove straight lines to reduce slate elements needed to draw the curve
			const float PixelArea = FMath::Pow(FMath::Min(TimeThreshold, ValueThreshold), 2.f);
			
			for (int32 PointIndex = 0; PointIndex < InterpolatingPoints.Num() - 3;)
			{
				const FVector2D& First = InterpolatingPoints[0];
				const FVector2D& Second = InterpolatingPoints[1];
				const FVector2D& Third = InterpolatingPoints[2];

				const float LineArea = FMath::Abs(First.X * (Second.Y - Third.Y) + Second.X * (Third.Y - First.Y) + Third.X * (First.Y - Third.Y));
				if (LineArea < PixelArea)
				{
					InterpolatingPoints.RemoveAt(PointIndex + 1);
				}
				else
				{
					PointIndex++;
				}
			}

			InvokeCallback();
			SetFlags(ECurvePainterTaskStateFlags::Completed);
		}

		bWorking = false;
	}

	template <typename ChannelType>
	void FMovieSceneInterpolatingPointsDrawTask<ChannelType>::SetFlags(ECurvePainterTaskStateFlags NewFlags)
	{
		StateFlags.store(NewFlags);
	}

	template <typename ChannelType>
	bool FMovieSceneInterpolatingPointsDrawTask<ChannelType>::HasAnyFlags(ECurvePainterTaskStateFlags Flags) const
	{
		return EnumHasAnyFlags(StateFlags.load(), Flags);
	}

	template<typename ChannelType>
	void FMovieSceneInterpolatingPointsDrawTask<ChannelType>::RefineFullRangeInterpolatingPointsInternal(const ECurvePainterInterpolationRange InterpolationRange)
	{			
		const int32 StartingIndex = [&InterpolationRange, this]()
			{
				if (InterpolationRange == ECurvePainterInterpolationRange::FullRange ||
					InterpolationRange == ECurvePainterInterpolationRange::StartToInteractive)
				{
					return 0;
				}
				else
				{
					const double InteractiveEnd = InteractiveTimeEnd.GetValue();
					const int32 StartingIndex = InterpolatingPoints.IndexOfByPredicate(
						[this, &InteractiveEnd](const FVector2D& InterpolatingPoint)
						{
							return InteractiveEnd <= InterpolatingPoint.X;
						});

					return StartingIndex != INDEX_NONE ? StartingIndex : InterpolatingPoints.Num() - 1;
				}
			}();

		const int32 EndingIndex = [&InterpolationRange, this]()
			{
				if (InterpolationRange == ECurvePainterInterpolationRange::FullRange ||
					InterpolationRange == ECurvePainterInterpolationRange::InteractiveToEnd)
				{
					return InterpolatingPoints.Num() - 1;
				}
				else
				{
					const double InteractiveStart = InteractiveTimeStart.GetValue();
					const int32 EndingIndex = InterpolatingPoints.IndexOfByPredicate(
						[this, &InteractiveStart](const FVector2D& InterpolatingPoint)
						{
							return InteractiveStart >= InterpolatingPoint.X;
						});

					return EndingIndex != INDEX_NONE ? EndingIndex : InterpolatingPoints.Num() - 1;
				}
			}();

		constexpr float InterpTimes[] = { 0.25f, 0.5f, 0.6f };
		for (int32 Index = StartingIndex; Index < EndingIndex; Index++)
		{
			const FVector2D& Lower = InterpolatingPoints[Index];
			const FVector2D& Upper = InterpolatingPoints[Index + 1];

			if ((Upper.X - Lower.X) >= TimeThreshold)
			{
				bool bSegmentIsLinear = true;

				FVector2D Evaluated[UE_ARRAY_COUNT(InterpTimes)] = { FVector2D::ZeroVector };
				for (int32 InterpIndex = 0; InterpIndex < UE_ARRAY_COUNT(InterpTimes); ++InterpIndex)
				{
					double& EvalTime = Evaluated[InterpIndex].X;
					EvalTime = FMath::Lerp(Lower.X, Upper.X, InterpTimes[InterpIndex]);
					double Value = 0.0;

					PiecewiseCurve->Evaluate(EvalTime * TickResolution, Value);
					const double LinearValue = FMath::Lerp(Lower.Y, Upper.Y, InterpTimes[InterpIndex]);
					if (bSegmentIsLinear)
					{
						bSegmentIsLinear = FMath::IsNearlyEqual(Value, LinearValue, ValueThreshold);
					}

					Evaluated[InterpIndex].Y = Value;
				}

				if (!bSegmentIsLinear)
				{
					// Add the point
					InterpolatingPoints.Insert(Evaluated, UE_ARRAY_COUNT(Evaluated), Index + 1);
					--Index;
				}
			}
		}
	}

	template<typename ChannelType>
	void FMovieSceneInterpolatingPointsDrawTask<ChannelType>::DrawVisibleCurvePointsSynchronous(const TSharedRef<FMovieSceneCachedCurve<ChannelType>>& CachedCurve, const ChannelType& Channel)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FMovieSceneCurvePainterTas::DrawCurvePointsSynchronous);

		const TArray<const FFrameNumber>& Times = CachedCurve->GetTimes();
		const TArray<const ChannelValueType>& Values = CachedCurve->GetValues();

		const int32 StartingIndex = CachedCurve->GetStartingIndex();
		const int32 EndingIndex = CachedCurve->GetEndingIndex();

		const double StartTime = ScreenSpace.GetInputMin();
		const double EndTime = ScreenSpace.GetInputMax();

		const FFrameNumber StartFrame = (StartTime * TickResolution).FloorToFrame();
		const FFrameNumber EndFrame = (EndTime * TickResolution).CeilToFrame();

		// Add the lower bound of the visible space
		CurveValueType EvaluatedValue = 0;
		if (Channel.Evaluate(StartFrame, EvaluatedValue))
		{
			InterpolatingPoints.Emplace(StartTime, double(EvaluatedValue));
		}

		// Add all keys in-between
		for (int32 KeyIndex = StartingIndex; KeyIndex < EndingIndex; ++KeyIndex)
		{
			InterpolatingPoints.Emplace(Times[KeyIndex] / TickResolution, double(Values[KeyIndex].Value));
		}

		// Add the upper bound of the visible space
		if (Channel.Evaluate(EndFrame, EvaluatedValue))
		{
			InterpolatingPoints.Emplace(EndTime, double(EvaluatedValue));
		}

		int32 OldSize;
		do
		{
			OldSize = InterpolatingPoints.Num();
			RefineVisibleCurvePointsSynchronous(CachedCurve, Channel);
		} while (OldSize != InterpolatingPoints.Num());

		// Remember what was interpolated already
		InteractiveTimeStart = StartTime;
		InteractiveTimeEnd = EndTime;
	}

	template<typename ChannelType>
	void FMovieSceneInterpolatingPointsDrawTask<ChannelType>::RefineVisibleCurvePointsSynchronous(const TSharedRef<FMovieSceneCachedCurve<ChannelType>>& CachedCurve, const ChannelType& Channel)
	{
		const float InterpTimes[] = { 0.25f, 0.5f, 0.6f };

		for (int32 Index = 0; Index < InterpolatingPoints.Num() - 1; ++Index)
		{
			const FVector2D& Lower = InterpolatingPoints[Index];
			const FVector2D& Upper = InterpolatingPoints[Index + 1];

			if ((Upper.X - Lower.X) >= TimeThreshold)
			{
				bool bSegmentIsLinear = true;

				FVector2D Evaluated[UE_ARRAY_COUNT(InterpTimes)] = {};

				for (int32 InterpIndex = 0; InterpIndex < UE_ARRAY_COUNT(InterpTimes); ++InterpIndex)
				{
					double& EvalTime = Evaluated[InterpIndex].X;

					EvalTime = FMath::Lerp(Lower.X, Upper.X, InterpTimes[InterpIndex]);

					CurveValueType Value = 0.0;
					Channel.Evaluate(EvalTime * TickResolution, Value);

					const CurveValueType LinearValue = FMath::Lerp(Lower.Y, Upper.Y, InterpTimes[InterpIndex]);
					if (bSegmentIsLinear)
					{
						bSegmentIsLinear = FMath::IsNearlyEqual(Value, LinearValue, ValueThreshold);
					}

					Evaluated[InterpIndex].Y = Value;
				}

				if (!bSegmentIsLinear)
				{
					// Add the point
					InterpolatingPoints.Insert(Evaluated, UE_ARRAY_COUNT(Evaluated), Index + 1);
					--Index;
				}
			}
		}
	}

	template<typename ChannelType>
	void FMovieSceneInterpolatingPointsDrawTask<ChannelType>::InvokeCallback()
	{
		TArray<int32> KeyOffsets;
		int32 InterpolatingPointIndex = 0;
		for (const FVector2D& KeyPoint : KeyPoints)
		{
			while (
				InterpolatingPoints.IsValidIndex(InterpolatingPointIndex) &&
				KeyPoint.X > InterpolatingPoints[InterpolatingPointIndex].X)
			{
				InterpolatingPointIndex++;
			}

			if (InterpolatingPoints.IsValidIndex(InterpolatingPointIndex))
			{
				KeyOffsets.Add(InterpolatingPointIndex);
			}
			else if (!InterpolatingPoints.IsEmpty())
			{
				KeyOffsets.Add(InterpolatingPoints.Num() - 1);
			}
		}

		Callback(InterpolatingPoints, KeyOffsets);
	}
}
