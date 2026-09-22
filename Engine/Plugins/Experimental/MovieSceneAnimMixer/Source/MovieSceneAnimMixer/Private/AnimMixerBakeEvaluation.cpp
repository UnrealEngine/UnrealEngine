// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimMixerBakeEvaluation.h"

#include "AnimMixerComponentTypes.h"
#include "Components/SkeletalMeshComponent.h"
#include "EntitySystem/BuiltInComponentTypes.h"
#include "EntitySystem/MovieSceneEntitySystemLinker.h"
#include "EntitySystem/MovieSceneEntitySystemRunner.h"
#include "EntitySystem/MovieSceneEntitySystemTask.h"
#include "EntitySystem/MovieSceneInstanceRegistry.h"
#include "EntitySystem/MovieSceneSequenceInstance.h"
#include "Evaluation/MovieScenePlayback.h"
#include "Evaluation/MovieSceneSequenceHierarchy.h"
#include "HAL/ThreadSafeCounter.h"
#include "MovieSceneAnimationMixerTrack.h"
#include "MovieSceneTransformTypes.h"
#include "Systems/MovieSceneMixerBakeTargetSystem.h"
#include "StructUtils/InstancedStruct.h"

namespace UE::MovieScene::AnimMixerBakeEvaluation
{

// Scope that saves the mixer track's target and bake system state on construction,
// and restores them + re-evaluates at the original time on destruction.
//
// The bake filter flows through the entity system via FMovieSceneMixerBakeTarget,
// so the mixer system applies it during evaluation without a separate lookup.

static FThreadSafeCounter GBakeScopeIDCounter;

/**
 * Maps times in a sequence's own space to the root-space times a bake must run in, since the runner
 * only accepts update requests for root instances. The breadcrumb trail is taken at the current
 * playhead, so a local time with several root solutions resolves to the nearest one.
 */
struct FBakeTimeSpace
{
	/** Reads its transform from the compiled hierarchy, so a sequence the playhead is not currently
	 *  inside still maps. */
	static FBakeTimeSpace Make(UMovieSceneEntitySystemLinker* Linker, const FBakeSequenceRef& SequenceRef);

	/** Always a root instance. */
	FInstanceHandle GetBakeInstanceHandle() const
	{
		return RootInstanceHandle;
	}

	/** False for a sequence that has not been evaluated yet. */
	bool IsValid() const
	{
		return bIsValid && RootInstanceHandle.IsValid();
	}

	/** Unset when the time is not reachable from the root, which happens when it falls outside a
	 *  loop or a clamp somewhere in the sub-sequence chain. */
	TOptional<FFrameTime> ToRootTime(FFrameTime LocalTime) const;

	/** The first instant of the sequence its parent section plays. Unset when the whole sequence
	 *  plays. */
	TOptional<FFrameTime> GetFirstPlayedTime() const
	{
		if (PlayedLocalRange.IsEmpty() || !PlayedLocalRange.HasLowerBound())
		{
			return TOptional<FFrameTime>();
		}
		return FFrameTime(PlayedLocalRange.GetLowerBoundValue());
	}

private:
	void HarvestBreadcrumbs(FInstanceRegistry* Registry);

	FInstanceHandle RootInstanceHandle;
	FMovieSceneSequenceTransform RootToLocal;
	FMovieSceneInverseSequenceTransform LocalToRoot;

	/** Trail taken at the current playhead, so a time with several solutions picks the nearest one. */
	FMovieSceneTransformBreadcrumbs Breadcrumbs;

	/** How much of the sequence its parent section plays, in the sequence's own space. */
	TRange<FFrameNumber> PlayedLocalRange = TRange<FFrameNumber>::Empty();
	bool bIsValid = false;
	bool bIsRootSequence = false;
};

FBakeTimeSpace FBakeTimeSpace::Make(
	UMovieSceneEntitySystemLinker* Linker,
	const FBakeSequenceRef& SequenceRef)
{
	FBakeTimeSpace Result;

	const FRootInstanceHandle RootInstanceHandle = SequenceRef.RootInstanceHandle;

	FInstanceRegistry* Registry = Linker ? Linker->GetInstanceRegistry() : nullptr;
	if (!Registry || !RootInstanceHandle.IsValid() || !Registry->IsHandleValid(RootInstanceHandle))
	{
		return Result;
	}

	Result.RootInstanceHandle = RootInstanceHandle;
	Result.bIsValid = true;

	if (SequenceRef.SequenceID == MovieSceneSequenceID::Root)
	{
		Result.bIsRootSequence = true;
		return Result;
	}

	const FSequenceInstance& RootInstance = Registry->GetInstance(RootInstanceHandle);
	const FMovieSceneSequenceHierarchy* Hierarchy = RootInstance.GetSharedPlaybackState()->GetHierarchy();
	const FMovieSceneSubSequenceData* SubData = Hierarchy ? Hierarchy->FindSubData(SequenceRef.SequenceID) : nullptr;
	if (!SubData)
	{
		return FBakeTimeSpace();
	}

	Result.RootToLocal = SubData->RootToSequenceTransform;
	Result.LocalToRoot = Result.RootToLocal.Inverse();
	Result.PlayedLocalRange = SubData->PlayRange.Value;

	Result.HarvestBreadcrumbs(Registry);
	return Result;
}

void FBakeTimeSpace::HarvestBreadcrumbs(FInstanceRegistry* Registry)
{
	// Transforming the current root time forwards leaves behind the trail that identifies which
	// loop iteration the sequence is currently on, which is what lets the inverse pick between
	// solutions.
	const FFrameTime CurrentRootTime = Registry->GetContext(RootInstanceHandle).GetTime();
	FTransformTimeParams HarvestParams;
	HarvestParams.HarvestBreadcrumbs(Breadcrumbs);
	RootToLocal.TransformTime(CurrentRootTime, HarvestParams);
}

TOptional<FFrameTime> FBakeTimeSpace::ToRootTime(FFrameTime LocalTime) const
{
	if (!bIsValid)
	{
		return TOptional<FFrameTime>();
	}
	if (bIsRootSequence)
	{
		return LocalTime;
	}

	// The inverse knows nothing about how much of the sub-sequence its parent section plays, and a
	// time outside that range bakes empty, which reads as a valid identity transform.
	FFrameTime EffectiveTime = LocalTime;

	if (!PlayedLocalRange.IsEmpty())
	{
		if (PlayedLocalRange.HasLowerBound() && LocalTime.FrameNumber < PlayedLocalRange.GetLowerBoundValue())
		{
			return TOptional<FFrameTime>();
		}
		else if (PlayedLocalRange.HasUpperBound() && LocalTime.FrameNumber >= PlayedLocalRange.GetUpperBoundValue())
		{
			// The range is half-open but a whole-range bake samples its end bound, so hold the last
			// played instant rather than leaving the final key on the reference pose.
			if (LocalTime.FrameNumber > PlayedLocalRange.GetUpperBoundValue())
			{
				return TOptional<FFrameTime>();
			}
			EffectiveTime = FFrameTime(PlayedLocalRange.GetUpperBoundValue() - 1);
		}
	}

	return LocalToRoot.TryTransformTime(EffectiveTime, Breadcrumbs);
}

struct FBakeEvaluationScope
{
	UMovieSceneEntitySystemLinker* Linker;
	FInstanceHandle InstanceHandle;
	UMovieSceneAnimationMixerTrack* MixerTrack;
	UMovieSceneMixerBakeTargetSystem* BakeSystem;
	FMovieSceneEntitySystemRunner* Runner;
	FMovieSceneContext OriginalContext;
	TInstancedStruct<FMovieSceneMixedAnimationTarget> OriginalTarget;
	TSharedPtr<FTransform> CaptureTarget;
	TSharedPtr<FTransform> CaptureAccumTarget;

	FBakeEvaluationScope(
		UMovieSceneEntitySystemLinker* InLinker,
		FInstanceHandle InInstanceHandle,
		UMovieSceneAnimationMixerTrack* InMixerTrack,
		const FBakeFilter& Filter)
		: Linker(InLinker)
		, InstanceHandle(InInstanceHandle)
		, MixerTrack(InMixerTrack)
	{
		Runner = &Linker->GetRunner().Get();
		check(Runner);

		// Save original context
		FInstanceRegistry* Registry = Linker->GetInstanceRegistry();
		OriginalContext = Registry->GetContext(InstanceHandle);

		// Save original target, then swap to a bake target carrying the filter.
		// The filter fields on FMovieSceneMixerBakeTarget flow through entity
		// import into the mixer system's evaluation.
		OriginalTarget = MixerTrack->MixedAnimationTarget;

		FMovieSceneMixerBakeTarget BakeTarget;
		BakeTarget.ScopeID = GBakeScopeIDCounter.Increment();
		BakeTarget.Filter = Filter;

		// When the bake includes root motion conversion, capture the
		// animation-space root alongside the world-space result.
		if (!Filter.bSkipRootMotionConversion)
		{
			CaptureTarget = MakeShared<FTransform>(FTransform::Identity);
			BakeTarget.Filter.CaptureAnimSpaceRoot = CaptureTarget;

			CaptureAccumTarget = MakeShared<FTransform>(FTransform::Identity);
			BakeTarget.Filter.CaptureAnimSpaceAccumulated = CaptureAccumTarget;
		}

		MixerTrack->MixedAnimationTarget =
			TInstancedStruct<FMovieSceneMixedAnimationTarget>::Make<FMovieSceneMixerBakeTarget>(MoveTemp(BakeTarget));

		// Force full entity re-import so existing entities pick up the bake target
		InvalidateEntities();

		// Activate the bake target system
		BakeSystem = Linker->FindSystem<UMovieSceneMixerBakeTargetSystem>();
		if (!BakeSystem)
		{
			BakeSystem = Linker->LinkSystem<UMovieSceneMixerBakeTargetSystem>();
		}
		check(BakeSystem);
		BakeSystem->bBakeActive = true;
		BakeSystem->BakedResults.Reset();
		BakeSystem->BakeDeltaTime = 0.0f;

		// Reset so the bake does not inherit node state from playback or from the previous bake.
		BakeSystem->ResetNodeEvaluators();
	}

	~FBakeEvaluationScope()
	{
		// Deactivate bake
		BakeSystem->bBakeActive = false;
		BakeSystem->BakeDeltaTime = 0.0f;
		BakeSystem->ResetNodeEvaluators();

		// Restore original target
		MixerTrack->MixedAnimationTarget = OriginalTarget;

		// Force full entity re-import so entities pick up the restored original target
		InvalidateEntities();

		// Re-evaluate at the original time to restore current-frame state.
		// This uses the full flush (including Finalization) since we need the
		// original target systems to re-apply to the mesh.
		Runner->QueueUpdate(OriginalContext, InstanceHandle);
		Runner->Flush();
	}

	// Invalidate the sequence instance's entity cache so the next Import
	// phase forces a full re-import of all entities with current component values.
	void InvalidateEntities()
	{
		FInstanceRegistry* Registry = Linker->GetInstanceRegistry();
		if (Registry->IsHandleValid(InstanceHandle))
		{
			FSequenceInstance& Instance = Registry->MutateInstance(InstanceHandle);
			Instance.InvalidateCachedData();
		}
	}

	// Sets the gap to the next bake sample in the root sequence's time, so stateful nodes advance as
	// they would during playback instead of seeing no time pass.
	void SetSampleInterval(FFrameTime RootFrameStep)
	{
		BakeSystem->BakeDeltaTime = OriginalContext.GetFrameRate().AsSeconds(RootFrameStep);
	}

	// Evaluate at a single time, capturing the bake result.
	// Sets bSilent + bHasJumped to suppress event triggers and side effects.
	FBakeResult FlushAtTime(FFrameTime Time)
	{
		FFrameRate FrameRate = OriginalContext.GetFrameRate();
		FMovieSceneEvaluationRange Range(Time, FrameRate);
		FMovieSceneContext BakeContext(Range, EMovieScenePlayerStatus::Jumping);
		BakeContext.SetHasJumped(true);
		BakeContext.SetIsSilent(true);

		int32 ResultIndexBefore = BakeSystem->BakedResults.Num();

		// The capture buffers live for the whole scope, so a sample whose conversion task never runs
		// would otherwise read back whatever the previous sample wrote.
		const FTransform NotWrittenSentinel(FQuat::Identity, FVector(TNumericLimits<double>::Max()));
		if (CaptureTarget)
		{
			*CaptureTarget = NotWrittenSentinel;
		}
		if (CaptureAccumTarget)
		{
			*CaptureAccumTarget = NotWrittenSentinel;
		}

		Runner->QueueUpdate(BakeContext, InstanceHandle);
		Runner->Flush();

		FBakeResult Result;
		Result.Time = Time;
		if (BakeSystem->BakedResults.Num() > ResultIndexBefore)
		{
			UMovieSceneMixerBakeTargetSystem::FBakedResult& Baked = BakeSystem->BakedResults.Last();
			Result.RootMotionTransform = Baked.RootMotionTransform;
			Result.RefPoseHandle = MoveTemp(Baked.RefPoseHandle);
			Result.Pose = MoveTemp(Baked.Pose);
			Result.Curves = MoveTemp(Baked.Curves);
			Result.Attributes = MoveTemp(Baked.Attributes);
		}

		// When capture is active, the conversion task wrote the pre-conversion
		// value. Otherwise (bSkipRootMotionConversion), the result is already
		// in animation space.
		if (CaptureTarget && !CaptureTarget->Equals(NotWrittenSentinel))
		{
			Result.AnimationSpaceRootMotion = *CaptureTarget;
		}
		else
		{
			Result.AnimationSpaceRootMotion = Result.RootMotionTransform;
		}

		if (CaptureAccumTarget && !CaptureAccumTarget->Equals(NotWrittenSentinel))
		{
			Result.AnimSpaceAccumulatedTransform = *CaptureAccumTarget;
		}

		return Result;
	}
};

static FBakeResult EvaluateAtTimeIn(
	UMovieSceneEntitySystemLinker* Linker,
	const FBakeTimeSpace& TimeSpace,
	UMovieSceneAnimationMixerTrack* MixerTrack,
	FFrameTime Time,
	const FBakeFilter& Filter)
{
	const TOptional<FFrameTime> RootTime = TimeSpace.ToRootTime(Time);
	if (!Linker || !MixerTrack || !TimeSpace.IsValid() || !RootTime.IsSet())
	{
		return FBakeResult{ Time };
	}

	FBakeEvaluationScope Scope(Linker, TimeSpace.GetBakeInstanceHandle(), MixerTrack, Filter);

	FBakeResult Result = Scope.FlushAtTime(RootTime.GetValue());

	// Report back in the caller's space so sample times stay comparable to the times it asked for.
	Result.Time = Time;
	return Result;
}

FBakeResult EvaluateAtTime(
	UMovieSceneEntitySystemLinker* Linker,
	const FBakeSequenceRef& SequenceRef,
	UMovieSceneAnimationMixerTrack* MixerTrack,
	FFrameTime Time,
	const FBakeFilter& Filter)
{
	return EvaluateAtTimeIn(
		Linker,
		FBakeTimeSpace::Make(Linker, SequenceRef),
		MixerTrack, Time, Filter);
}


FBakeResult EvaluateAtFirstPlayedTime(
	UMovieSceneEntitySystemLinker* Linker,
	const FBakeSequenceRef& SequenceRef,
	UMovieSceneAnimationMixerTrack* MixerTrack,
	FFrameTime Time,
	const FBakeFilter& Filter)
{
	const FBakeTimeSpace TimeSpace =
		FBakeTimeSpace::Make(Linker, SequenceRef);
	const TOptional<FFrameTime> FirstPlayed = TimeSpace.GetFirstPlayedTime();

	const FFrameTime EffectiveTime = (FirstPlayed.IsSet() && Time < FirstPlayed.GetValue())
		? FirstPlayed.GetValue()
		: Time;

	return EvaluateAtTimeIn(Linker, TimeSpace, MixerTrack, EffectiveTime, Filter);
}

static TArray<FBakeResult> EvaluateRangeIn(
	UMovieSceneEntitySystemLinker* Linker,
	const FBakeTimeSpace& TimeSpace,
	UMovieSceneAnimationMixerTrack* MixerTrack,
	FFrameTime StartTime,
	FFrameTime FrameStep,
	int32 NumSamples,
	const FBakeFilter& Filter)
{
	TArray<FBakeResult> Results;

	if (!Linker || !MixerTrack || !TimeSpace.IsValid() || NumSamples <= 0)
	{
		return Results;
	}

	Results.Reserve(NumSamples);

	FBakeEvaluationScope Scope(Linker, TimeSpace.GetBakeInstanceHandle(), MixerTrack, Filter);

	// The step is in the sequence's own time, while the nodes advance on root time. A sub-sequence
	// playing at a rate, or on a different tick resolution, covers a different amount of root time per
	// step, so the interval is measured between the root times of consecutive samples.
	TOptional<FFrameTime> PreviousRootTime;

	// The interval last measured, for a sample whose neighbour falls outside the played range and so
	// has no root time to measure against. The step itself is in local time and would be the wrong unit.
	TOptional<FFrameTime> LastRootInterval;

	FFrameTime CurrentTime = StartTime;
	for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
	{
		const TOptional<FFrameTime> RootTime = TimeSpace.ToRootTime(CurrentTime);
		if (RootTime.IsSet())
		{
			// The first sample has nothing behind it, so it takes the interval to the one ahead.
			const TOptional<FFrameTime> IntervalEnd = PreviousRootTime.IsSet() ? RootTime : TimeSpace.ToRootTime(CurrentTime + FrameStep);
			const FFrameTime IntervalStart = PreviousRootTime.IsSet() ? PreviousRootTime.GetValue() : RootTime.GetValue();
			if (IntervalEnd.IsSet())
			{
				LastRootInterval = IntervalEnd.GetValue() - IntervalStart;
			}
			Scope.SetSampleInterval(LastRootInterval.IsSet() ? LastRootInterval.GetValue() : FrameStep);

			FBakeResult& Result = Results.Add_GetRef(Scope.FlushAtTime(RootTime.GetValue()));
			Result.Time = CurrentTime;
		}
		else
		{
			// Keep the array aligned with the requested samples so callers can index by sample.
			Results.Add(FBakeResult{ CurrentTime });
		}
		PreviousRootTime = RootTime;
		CurrentTime += FrameStep;
	}

	return Results;
}

TArray<FBakeResult> EvaluateRange(
	UMovieSceneEntitySystemLinker* Linker,
	const FBakeSequenceRef& SequenceRef,
	UMovieSceneAnimationMixerTrack* MixerTrack,
	FFrameTime StartTime,
	FFrameTime FrameStep,
	int32 NumSamples,
	const FBakeFilter& Filter)
{
	return EvaluateRangeIn(
		Linker, FBakeTimeSpace::Make(Linker, SequenceRef),
		MixerTrack, StartTime, FrameStep, NumSamples, Filter);
}


} // namespace UE::MovieScene::AnimMixerBakeEvaluation
