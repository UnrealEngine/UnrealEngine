// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cache/MovieSceneCurveCachePool.h"
#include "CurveEditorScreenSpace.h"
#include "Misc/FrameRate.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

namespace UE::MovieScene { struct FPiecewiseCurve; }

namespace UE::MovieSceneTools
{
	template <typename ChannelType> class FMovieSceneCachedCurve;

	/** 
	 * A task to draw interpolating points.
	 * Draws interpolation for the visible space when interactive, but also the full range of the curve.
	 */
	template <typename ChannelType>
	struct FMovieSceneInterpolatingPointsDrawTask
		: public IMovieSceneInterpolatingPointsDrawTask
	{		
		/** The type of channel value structs */
		using ChannelValueType = typename ChannelType::ChannelValueType;
		using CurveValueType = typename ChannelType::CurveValueType;

	public:
		FMovieSceneInterpolatingPointsDrawTask(
			const TSharedRef<FMovieSceneCachedCurve<ChannelType>>& CachedCurve,
			const ChannelType& MovieSceneChannel,
			const bool bInteractive,
			const TFunction<void(TArray<FVector2D> /** OutInterpolatedPoints */, TArray<int32> /** OutKeyOffsets */)>& InCallback);

		//~ Begin IMovieSceneInterpolatingPointsDrawTask interface
		virtual void SetFlags(ECurvePainterTaskStateFlags NewFlags) override;
		virtual bool HasAnyFlags(ECurvePainterTaskStateFlags Flags) const override;
		virtual void RefineFullRangeInterpolatingPoints() override;
		//~ End IMovieSceneInterpolatingPointsDrawTask interface

	private:
		/** Describs wich part of the curve is interpolated in RefineFullRangeInterpolatingPoints */
		enum class ECurvePainterInterpolationRange : uint8
		{
			/** Draws the full range of interpolating points */
			FullRange,

			/** Draws from the start to the already interactively interpolated range */
			StartToInteractive,

			/** Draws from the already interactively interpolated range to the end */
			InteractiveToEnd
		};

		/** 
		 * Refines the full range of the interpolating points. 
		 * Internal logic to allow to skip over the interactively painted area if this is an interactive task.
		 */
		void RefineFullRangeInterpolatingPointsInternal(const ECurvePainterInterpolationRange InterpolationRange);

		/** 
		 * Utility to darw the visible part of the curve synchronously. Useful for interactive edits.
		 * Note this uses the channel, this is faster than using the piecewise curve in the async counterpart.
		 */
		void DrawVisibleCurvePointsSynchronous(const TSharedRef<FMovieSceneCachedCurve<ChannelType>>& CachedCurve, const ChannelType& Channel);

		/** Utility to refine the visible part of the curve synchronously. Useful for interactive edits. */
		void RefineVisibleCurvePointsSynchronous(const TSharedRef<FMovieSceneCachedCurve<ChannelType>>& CachedCurve, const ChannelType& Channel);

		/** Calls back to the cached curve, forwarding interpolated points */
		void InvokeCallback();

		/** The callback to execute on completion */
		const TFunction<void(TArray<FVector2D> /** OutInterpolatedPoints */, TArray<int32> /** OutKeyOffsets */)> Callback;

		/** The screenspace in which we paint */
		FCurveEditorScreenSpace ScreenSpace;

		/** The current tick resolution */
		FFrameRate TickResolution;

		/** Threshold of visible times */
		double TimeThreshold = 0.0;

		/** Threshold of visible values */
		double ValueThreshold = 0.0;

		/** The curve as piecewise curve */
		TSharedPtr<UE::MovieScene::FPiecewiseCurve> PiecewiseCurve;

		/** The initial points that are being interpolated */
		TArray<FVector2D> KeyPoints;

		/** The (possibly not yet fully interpolated) interpolating points */
		TArray<FVector2D> InterpolatingPoints;

		/** The first frame that was painted interactively. Only set if this is an interactive task */
		TOptional<double> InteractiveTimeStart;

		/** The last frame that was painted interactively. Only set if this is an interactive task */
		TOptional<double> InteractiveTimeEnd;

		/** True while work is performed in this task. Useful to prevent from concurrency by design. */
		std::atomic<bool> bWorking = false;

		/** True if the task needs to iterate again */
		std::atomic<ECurvePainterTaskStateFlags> StateFlags = ECurvePainterTaskStateFlags::None;
	};
}
