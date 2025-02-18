// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAsyncCurvePainter.h"

#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "Cache/MovieSceneCachedCurve.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Channels/MovieScenePiecewiseCurve.h"
#include "CurveEditorScreenSpace.h"

namespace UE::MovieSceneTools
{
	template class FMovieSceneAsyncCurvePainter<FMovieSceneFloatChannel>;
	template class FMovieSceneAsyncCurvePainter<FMovieSceneDoubleChannel>;

	template <typename ChannelType>
	FMovieSceneAsyncCurvePainter<ChannelType>::FCurvePainterTask::FCurvePainterTask(
		const TSharedRef<FMovieSceneCachedCurve<ChannelType>>& CachedCurve,
		const TFunction<void(TArray<FVector2D>, TArray<int32>)>& InCallback)
		: Callback(InCallback)
		, ScreenSpace(CachedCurve->GetScreenSpace())
		, TickResolution(CachedCurve->GetTickResolution())
		, TimeThreshold(CachedCurve->GetTimeThreshold())	
		, ValueThreshold(CachedCurve->GetValueThreshold())
		, PiecewiseCurve(CachedCurve->GetPiecewiseCurve())
	{
		KeyPointsSource = CachedCurve->GetKeyPoints();
		InterpolatingPointsTarget = KeyPointsSource;
	}

	template <typename ChannelType>
	void FMovieSceneAsyncCurvePainter<ChannelType>::FCurvePainterTask::SetFlags(ECurvePainterTaskStateFlags NewFlags)
	{
		StateFlags.store(NewFlags);
	}

	template <typename ChannelType>
	bool FMovieSceneAsyncCurvePainter<ChannelType>::FCurvePainterTask::HasAnyFlags(ECurvePainterTaskStateFlags Flags) const
	{
		return EnumHasAnyFlags(StateFlags.load(), Flags);
	}

	template <typename ChannelType>
	void FMovieSceneAsyncCurvePainter<ChannelType>::PaintCurve(
		const TSharedRef<FMovieSceneCachedCurve<ChannelType>>& CachedCurve, 
		const bool bSynchronous,
		const TFunction<void(TArray<FVector2D> /** OutInterpolatedPoints */, TArray<int32> /** OutKeyOffsets */)>& InCallback)
	{
		static TSharedRef<FMovieSceneAsyncCurvePainter<ChannelType>> Instance = []() 
			{
				const TSharedRef<FMovieSceneAsyncCurvePainter<ChannelType>> NewInstance = MakeShared<FMovieSceneAsyncCurvePainter<ChannelType>>();
				
				// Core delegates have to be bound on the game thread to avoid any concurrency
				AsyncTask(ENamedThreads::GameThread,
					[NewInstance]()
					{
						FCoreDelegates::OnEndFrame.AddSP(NewInstance, &FMovieSceneAsyncCurvePainter<ChannelType>::OnEndFrame);
					});

				return NewInstance;
			}(); 

		Instance->AddTask(CachedCurve, bSynchronous, InCallback);
	}


	template <typename ChannelType>
	void FMovieSceneAsyncCurvePainter<ChannelType>::AddTask(
		const TSharedRef<FMovieSceneCachedCurve<ChannelType>>& CachedCurve,
		const bool bSynchronous,
		const TFunction<void(TArray<FVector2D> /** OutInterpolatedPoints */, TArray<int32> /** OutKeyOffsets */)>& InCallback)
	{
		const FScopeLock Lock(&AccessTasksCritSec);

		const TSharedRef<FCurvePainterTask> Task = MakeShared<FCurvePainterTask>(CachedCurve, InCallback);
		if (bSynchronous)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FMovieSceneAsyncCurvePainter DrawInterpolatiedPointsSynchronous);
			int32 OldSize;
			do
			{
				OldSize = Task->InterpolatingPointsTarget.Num();
				RefineCurvePoints(Task);
			} while (OldSize != Task->InterpolatingPointsTarget.Num());
		}
		else
		{
			TSharedPtr<FCurvePainterTask>* RunningTaskPtr = CachedCurveToTaskMap.Find(CachedCurve);
			if (RunningTaskPtr && (*RunningTaskPtr).IsValid())
			{
				// Let a currently running task know he's now void
				(*RunningTaskPtr)->SetFlags(ECurvePainterTaskStateFlags::Void);
				// Set the new task
				(*RunningTaskPtr) = Task;
			}
			else
			{
				// Add the new task
				CachedCurveToTaskMap.Add(CachedCurve, Task);
			}
		}
	}

	template <typename ChannelType>
	void FMovieSceneAsyncCurvePainter<ChannelType>::OnEndFrame()
	{
		const FScopeLock Lock(&AccessTasksCritSec);

		// Avoid any concurrency while work is ongoing
		if (bWorking)
		{
			return;
		}

		// Remove completed and void tasks
		for (typename TMap<TSharedPtr<FMovieSceneCachedCurve<ChannelType>>, TSharedPtr<FCurvePainterTask>>::TIterator It(CachedCurveToTaskMap); It; ++It)
		{
			if ((*It).Value->HasAnyFlags(ECurvePainterTaskStateFlags::Completed | ECurvePainterTaskStateFlags::Void))
			{
				It.RemoveCurrent();
			}
		}
		if (CachedCurveToTaskMap.IsEmpty())
		{
			return;
		}
		TArray<TSharedPtr<FCurvePainterTask>> Tasks;
		CachedCurveToTaskMap.GenerateValueArray(Tasks);

		UE::Tasks::Launch(UE_SOURCE_LOCATION,
			[Tasks, this]()
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FMovieSceneAsyncCurvePainter DrawInterpolatiedPointsAsync);
				
				bWorking = true;
				
				ParallelFor(Tasks.Num(),
					[&Tasks, this](int32 Index)
					{
						RefineCurvePoints(Tasks[Index].ToSharedRef());
					});

				bWorking = false;
			}, LowLevelTasks::ETaskPriority::BackgroundNormal);
	}

	template <typename ChannelType>
	void FMovieSceneAsyncCurvePainter<ChannelType>::RefineCurvePoints(const TSharedRef<FCurvePainterTask>& Task)
	{
		TArray<FVector2D>& InterpolatingPoints = Task->InterpolatingPointsTarget;

		const int32 OldSize = InterpolatingPoints.Num();

		constexpr float InterpTimes[] = { 0.25f, 0.5f, 0.6f };
		for (int32 Index = 0; Index < InterpolatingPoints.Num() - 1; Index++)
		{
			const FVector2D& Lower = InterpolatingPoints[Index];
			const FVector2D& Upper = InterpolatingPoints[Index + 1];

			if ((Upper.X - Lower.X) >= Task->TimeThreshold)
			{
				bool bSegmentIsLinear = true;

				FVector2D Evaluated[UE_ARRAY_COUNT(InterpTimes)] = { FVector2D::ZeroVector };
				for (int32 InterpIndex = 0; InterpIndex < UE_ARRAY_COUNT(InterpTimes); ++InterpIndex)
				{
					double& EvalTime = Evaluated[InterpIndex].X;
					EvalTime = FMath::Lerp(Lower.X, Upper.X, InterpTimes[InterpIndex]);
					double Value = 0.0;

					Task->PiecewiseCurve->Evaluate(EvalTime * Task->TickResolution, Value);
					const double LinearValue = FMath::Lerp(Lower.Y, Upper.Y, InterpTimes[InterpIndex]);
					if (bSegmentIsLinear)
					{
						bSegmentIsLinear = FMath::IsNearlyEqual(Value, LinearValue, Task->ValueThreshold);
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

		const int32 NewSize = InterpolatingPoints.Num();
		if (OldSize == NewSize)
		{
			TArray<int32> KeyOffsets;
			int32 Offset = 0;
			for (int32 InterpPointIndex = 0; InterpPointIndex < InterpolatingPoints.Num(); InterpPointIndex++)
			{
				if (Task->KeyPointsSource.Num() <= Offset)
				{
					KeyOffsets.Add(InterpPointIndex);
					break;
				}
				else if (InterpolatingPoints[InterpPointIndex].X >= Task->KeyPointsSource[Offset].X)
				{
					KeyOffsets.Add(InterpPointIndex);
					Offset++;
				}
			}

			Task->Callback(InterpolatingPoints, KeyOffsets);
			Task->SetFlags(ECurvePainterTaskStateFlags::Completed);
		}
	}
}
