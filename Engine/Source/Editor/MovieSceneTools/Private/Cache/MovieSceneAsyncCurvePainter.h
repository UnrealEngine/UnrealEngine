// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CurveEditorScreenSpace.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/FrameRate.h"
#include "Templates/SharedPointer.h"
#include <atomic>

namespace UE::MovieScene { struct FPiecewiseCurve; }
namespace UE::MovieSceneTools
{
	template <typename ChannelType> class FMovieSceneCachedCurve;

	/** States of a task in the worker */
	enum class ECurvePainterTaskStateFlags : uint8
	{
		None = 0x00,
		/** The task is waiting to be processed */
		Waiting = 0x01,
		/** The task successfully finished */
		Completed = 0x02,
		/** The task is running but no longer useful */
		Void = 0x04,
	};
	ENUM_CLASS_FLAGS(ECurvePainterTaskStateFlags);

	/** Paints a curve to its draw params possibly asynchornously */
	template <typename ChannelType>
	class FMovieSceneAsyncCurvePainter
		: public TSharedFromThis<FMovieSceneAsyncCurvePainter<ChannelType>>
	{
	public:
		/** Paints a curve, possibly asynchronously */
		static void PaintCurve(
			const TSharedRef<FMovieSceneCachedCurve<ChannelType>>& CachedCurve, 
			const bool bSynchronous,
			const TFunction<void(TArray<FVector2D> /** OutInterpolatedPoints */, TArray<int32> /** OutKeyOffsets */)>& InCallback);

	private:
		/** A task for the the worker */
		struct FCurvePainterTask
			: public TSharedFromThis<FCurvePainterTask>
		{
		public:
			FCurvePainterTask(
				const TSharedRef<FMovieSceneCachedCurve<ChannelType>>& CachedCurve, 
				const TFunction<void(TArray<FVector2D> /** OutInterpolatedPoints */, TArray<int32> /** OutKeyOffsets */)>& InCallback);

			/** The callback on completion */
			const TFunction<void(TArray<FVector2D> /** OutInterpolatedPoints */, TArray<int32> /** OutKeyOffsets */)> Callback;

		private:
			// Allow the worker to work access data		
			friend class FMovieSceneAsyncCurvePainter<ChannelType>;

			/** Sets flags for this task */
			void SetFlags(ECurvePainterTaskStateFlags NewFlags);

			/** Returns true if the task has the specified flag set */
			bool HasAnyFlags(ECurvePainterTaskStateFlags Flags) const;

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

			/** The initial points to start interpolating from */
			TArray<FVector2D> KeyPointsSource;

			/** The points to interpolate */
			TArray<FVector2D> InterpolatingPointsTarget;

			/** True if the task needs to iterate again */
			std::atomic<ECurvePainterTaskStateFlags> StateFlags = ECurvePainterTaskStateFlags::Waiting;
		};

		/** Adds a new task to the worker */
		void AddTask(
			const TSharedRef<FMovieSceneCachedCurve<ChannelType>>& CachedCurve,
			const bool bSynchronous,
			const TFunction<void(TArray<FVector2D> /** OutInterpolatedPoints */, TArray<int32> /** OutKeyOffsets */)>& InCallback);

		/** Called on end frame. Updates work on tick */
		void OnEndFrame();

		/** Refines curve points once */
		void RefineCurvePoints(const TSharedRef<FCurvePainterTask>& Task);
		
		/** A map of cached curves with their related tasks that need to be performed asynchronous */
		TMap<TSharedPtr<FMovieSceneCachedCurve<ChannelType>>, TSharedPtr<FCurvePainterTask>> CachedCurveToTaskMap;

		/** True while work is ongoing */
		std::atomic<bool> bWorking = false;

		/** Critical section to access tasks */
		FCriticalSection AccessTasksCritSec;

		/** Critical section to enter when binding OnEndFrame from different threads */
		FCriticalSection BindOnEndFrameCritSec;
	};
}
