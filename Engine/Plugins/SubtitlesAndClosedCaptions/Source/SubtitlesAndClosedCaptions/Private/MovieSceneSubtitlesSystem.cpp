// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneSubtitlesSystem.h"

#include "EntitySystem/BuiltInComponentTypes.h"
#include "EntitySystem/MovieSceneEntitySystemLinker.h"
#include "EntitySystem/MovieSceneEntitySystemRunner.h"
#include "EntitySystem/MovieSceneEntitySystemTask.h"
#include "EntitySystem/MovieSceneInstanceRegistry.h"
#include "Evaluation/MovieScenePlayback.h"

#include "MovieSceneSubtitleComponentTypes.h"
#include "MovieSceneSubtitleSection.h"
#include "SubtitleDataComponent.h"
#include "Subtitles/SubtitlesAndClosedCaptionsDelegates.h"
#include "Subtitles/SubtitlesAndClosedCaptionsTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneSubtitlesSystem)

using namespace UE::MovieScene;

namespace UE::MovieScene
{

struct FEvaluateSubtitles
{
	FEvaluateSubtitles(UMovieSceneSubtitlesSystem* InSystem, const FInstanceRegistry& InInstanceRegistry)
		: System(InSystem)
		, InstanceRegistry(InInstanceRegistry)
	{
	}

	void ForEachAllocation(
		const FEntityAllocation* Allocation,
		TRead<FMovieSceneEntityID> EntityIDs,
		TRead<FInstanceHandle> SequenceInstanceHandles,
		TRead<FSubtitleDataComponent> SubtitleData) const
	{
		check(Allocation);
		check(EntityIDs.IsValid() && SequenceInstanceHandles.IsValid() && SubtitleData.IsValid());

		const int32 Num = Allocation->Num();
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const FSequenceInstance& SequenceInstance = InstanceRegistry.GetInstance(SequenceInstanceHandles[Index]);

			System->SetDesiredCues(EntityIDs[Index], GatherCuesUnderPlayhead(SequenceInstance.GetContext(), SubtitleData[Index]));
		}
	}

	void PostTask() const
	{
		System->FlushPendingCues();
	}

private:

	// The section's cues whose window contains the playhead. Empty means none of its cues should be displayed.
	static TArray<FSubtitleAssetData> GatherCuesUnderPlayhead(const FMovieSceneContext& Context, const FSubtitleDataComponent& SubtitleData)
	{
		TArray<FSubtitleAssetData> Cues;

		const UMovieSceneSubtitleSection* SubtitleSection = SubtitleData.SubtitleSection;
		if (!ensureMsgf(SubtitleSection, TEXT("No valid subtitle section found in subtitles data!")))
		{
			return Cues;
		}

		const USubtitleAsset* SubtitleAsset = SubtitleSection->GetSubtitle();
		if (!ensureMsgf(SubtitleAsset, TEXT("No valid subtitle found in subtitle section!")))
		{
			return Cues;
		}

		const FFrameNumber FirstSubtitleFrame = SubtitleSection->GetRange().GetLowerBoundValue();
		const FFrameNumber LastSubtitleFrame = SubtitleSection->GetRange().GetUpperBoundValue();
		const FFrameNumber LastEvaluatedFrame = Context.GetFrameNumberRange().GetUpperBoundValue();

		if (LastEvaluatedFrame < FirstSubtitleFrame || LastEvaluatedFrame >= LastSubtitleFrame)
		{
			return Cues;
		}

		const FFrameRate FrameRate = Context.GetFrameRate();
		for (const FSubtitleAssetData& Entry : SubtitleAsset->Subtitles)
		{
			// A subtitle asset may hold several cues, each offset from the start of the section, so each gets its
			// own window to test the playhead against.
			const FFrameTime StartOffset = Entry.StartOffset * FrameRate;
			const FFrameNumber FirstOffsetSubtitleFrame = FirstSubtitleFrame + StartOffset.FrameNumber;

			const FFrameTime LastFrameTime = Entry.Duration * FrameRate;
			const FFrameNumber LastOffsetSubtitleFrame = FirstOffsetSubtitleFrame + LastFrameTime.FrameNumber;

			if (LastEvaluatedFrame >= FirstOffsetSubtitleFrame && LastEvaluatedFrame < LastOffsetSubtitleFrame)
			{
				// Unique because the subtitles subsystem identifies subtitles by value: two cues that compare equal
				// are one entry in its queue, so an entity can only hold one of them.
				Cues.AddUnique(Entry);
			}
		}

		return Cues;
	}

	UMovieSceneSubtitlesSystem* System;
	const FInstanceRegistry& InstanceRegistry;
};

} // namespace UE::MovieScene


UMovieSceneSubtitlesSystem::UMovieSceneSubtitlesSystem(const FObjectInitializer& ObjInit)
	: UMovieSceneEntitySystem(ObjInit)
{
	FMovieSceneSubtitleComponentTypes* SubtitlesComponents = FMovieSceneSubtitleComponentTypes::Get();
	check(SubtitlesComponents);

	RelevantComponent = SubtitlesComponents->SubtitleData;

	// Scheduling evaluates the playhead; Instantiation is the last phase in which entities that are going away are
	// still present, so it's where their cues stop.
	Phase = ESystemPhase::Instantiation | ESystemPhase::Scheduling;
}

UMovieSceneSubtitlesSystem::~UMovieSceneSubtitlesSystem()
{
	check(PendingStops.IsEmpty() && PendingStarts.IsEmpty());
}

void UMovieSceneSubtitlesSystem::OnLink()
{
	check(Linker);

	// Cleared for this system by the linker in SystemUnlinked, so it doesn't need unbinding in OnUnlink.
	Linker->Events.AbandonLinker.AddUObject(this, &UMovieSceneSubtitlesSystem::HandleAbandonLinker);
}

void UMovieSceneSubtitlesSystem::OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler)
{
	const FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	check(BuiltInComponents);

	const FMovieSceneSubtitleComponentTypes* SubtitleComponents = FMovieSceneSubtitleComponentTypes::Get();
	check(SubtitleComponents);

	check(Linker);
	const FInstanceRegistry* InstanceRegistry = Linker->GetInstanceRegistry();
	check(InstanceRegistry);

	FTaskID EvaluateTask = FEntityTaskBuilder()
		.ReadEntityIDs()
		.Read(BuiltInComponents->InstanceHandle)
		.Read(SubtitleComponents->SubtitleData)
		.FilterNone({ BuiltInComponents->Tags.NeedsUnlink, BuiltInComponents->Tags.Finished, BuiltInComponents->Tags.Ignored })
		.SetDesiredThread(ENamedThreads::GameThread)
		.Schedule_PerAllocation<FEvaluateSubtitles>(&Linker->EntityManager, TaskScheduler, this, *InstanceRegistry);
}

void UMovieSceneSubtitlesSystem::OnRun(FSystemTaskPrerequisites& InPrerequisites, FSystemSubsequentTasks& Subsequents)
{
	check(Linker);

	if (Linker->GetRunner()->GetCurrentPhase() == ESystemPhase::Instantiation)
	{
		StopCuesForUnlinkedEntities();
		return;
	}

	const FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	check(BuiltInComponents);

	const FMovieSceneSubtitleComponentTypes* SubtitleComponents = FMovieSceneSubtitleComponentTypes::Get();
	check(SubtitleComponents);

	const FInstanceRegistry* InstanceRegistry = Linker->GetInstanceRegistry();
	check(InstanceRegistry);

	FEntityTaskBuilder()
		.ReadEntityIDs()
		.Read(BuiltInComponents->InstanceHandle)
		.Read(SubtitleComponents->SubtitleData)
		.FilterNone({ BuiltInComponents->Tags.NeedsUnlink, BuiltInComponents->Tags.Finished, BuiltInComponents->Tags.Ignored })
		.SetDesiredThread(ENamedThreads::GameThread)
		.template Dispatch_PerAllocation<FEvaluateSubtitles>(&Linker->EntityManager, InPrerequisites, &Subsequents, this, *InstanceRegistry);
}

void UMovieSceneSubtitlesSystem::OnUnlink()
{
	StopAllQueuedCues();
}

void UMovieSceneSubtitlesSystem::OnCleanTaggedGarbage()
{
	// Entities discarded as garbage are tagged NeedsUnlink and freed without the instantiation phase running.
	StopCuesForUnlinkedEntities();
}

void UMovieSceneSubtitlesSystem::HandleAbandonLinker(UMovieSceneEntitySystemLinker* InLinker)
{
	// Broadcast ahead of FMovieSceneEntitySystemGraph::Shutdown, which abandons systems rather than unlinking them.
	StopAllQueuedCues();
}

void UMovieSceneSubtitlesSystem::SetDesiredCues(FMovieSceneEntityID EntityID, TArray<FSubtitleAssetData>&& DesiredCues)
{
	TArray<FSubtitleAssetData>* QueuedCues = QueuedCuesByEntity.Find(EntityID);
	if (QueuedCues == nullptr)
	{
		if (DesiredCues.IsEmpty())
		{
			return;
		}

		for (const FSubtitleAssetData& DesiredCue : DesiredCues)
		{
			AcquireCue(DesiredCue);
		}

		QueuedCuesByEntity.Add(EntityID, MoveTemp(DesiredCues));
		return;
	}

	if (*QueuedCues == DesiredCues)
	{
		return;
	}

	for (const FSubtitleAssetData& QueuedCue : *QueuedCues)
	{
		if (!DesiredCues.Contains(QueuedCue))
		{
			ReleaseCue(QueuedCue);
		}
	}

	for (const FSubtitleAssetData& DesiredCue : DesiredCues)
	{
		if (!QueuedCues->Contains(DesiredCue))
		{
			AcquireCue(DesiredCue);
		}
	}

	if (DesiredCues.IsEmpty())
	{
		QueuedCuesByEntity.Remove(EntityID);
	}
	else
	{
		*QueuedCues = MoveTemp(DesiredCues);
	}
}

TPair<FSubtitleAssetData, int32>* UMovieSceneSubtitlesSystem::FindQueuedCue(const FSubtitleAssetData& Cue)
{
	return QueuedCueRefCounts.FindByPredicate(
		[&Cue](const TPair<FSubtitleAssetData, int32>& Candidate) { return Candidate.Key == Cue; });
}

void UMovieSceneSubtitlesSystem::AcquireCue(const FSubtitleAssetData& Cue)
{
	if (TPair<FSubtitleAssetData, int32>* QueuedCue = FindQueuedCue(Cue))
	{
		++QueuedCue->Value;
		return;
	}

	QueuedCueRefCounts.Emplace(Cue, 1);
	PendingStarts.AddUnique(Cue);
}

void UMovieSceneSubtitlesSystem::ReleaseCue(const FSubtitleAssetData& Cue)
{
	const int32 Index = QueuedCueRefCounts.IndexOfByPredicate(
		[&Cue](const TPair<FSubtitleAssetData, int32>& Candidate) { return Candidate.Key == Cue; });

	if (!ensure(QueuedCueRefCounts.IsValidIndex(Index)))
	{
		return;
	}

	if (--QueuedCueRefCounts[Index].Value <= 0)
	{
		QueuedCueRefCounts.RemoveAt(Index);
		PendingStops.AddUnique(Cue);
	}
}

void UMovieSceneSubtitlesSystem::FlushPendingCues()
{
	// A cue in both lists changed hands during this evaluation. Whether it should be queued now is settled by whether
	// anything still holds it, not by the order the entities happened to be visited in.
	for (int32 StopIndex = PendingStops.Num() - 1; StopIndex >= 0; --StopIndex)
	{
		const FSubtitleAssetData Cue = PendingStops[StopIndex];

		const int32 StartIndex = PendingStarts.IndexOfByKey(Cue);
		if (StartIndex == INDEX_NONE)
		{
			continue;
		}

		PendingStarts.RemoveAtSwap(StartIndex);

		if (FindQueuedCue(Cue) != nullptr)
		{
			PendingStops.RemoveAtSwap(StopIndex);
		}
	}

	// Stops run first: two cues with the same text are a single entry to the subsystem, so starting before stopping
	// would remove the entry that had just been queued.
	for (const FSubtitleAssetData& Cue : PendingStops)
	{
		FSubtitlesAndClosedCaptionsDelegates::StopSubtitle.ExecuteIfBound(Cue);
	}
	PendingStops.Reset();

	for (const FSubtitleAssetData& Cue : PendingStarts)
	{
		// StartOffset is overridden because the cue's offset is already part of the window it was matched against;
		// left unset, the subsystem would delay it a second time.
		FQueueSubtitleParameters Params{ Cue };
		Params.StartOffset = 0.f;

		FSubtitlesAndClosedCaptionsDelegates::QueueSubtitle.ExecuteIfBound(Params, ESubtitleTiming::ExternallyTimed);
	}
	PendingStarts.Reset();
}

void UMovieSceneSubtitlesSystem::StopCuesForUnlinkedEntities()
{
	if (QueuedCuesByEntity.IsEmpty())
	{
		return;
	}

	const FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	check(BuiltInComponents);

	const FMovieSceneSubtitleComponentTypes* SubtitleComponents = FMovieSceneSubtitleComponentTypes::Get();
	check(SubtitleComponents);

	check(Linker);

	auto ReleaseCues = [this](FEntityAllocationIteratorItem Item, TRead<FMovieSceneEntityID> EntityIDs)
	{
		const int32 Num = Item.GetAllocation()->Num();
		for (int32 Index = 0; Index < Num; ++Index)
		{
			TArray<FSubtitleAssetData> QueuedCues;
			if (QueuedCuesByEntity.RemoveAndCopyValue(EntityIDs[Index], QueuedCues))
			{
				for (const FSubtitleAssetData& Cue : QueuedCues)
				{
					ReleaseCue(Cue);
				}
			}
		}
	};

	FEntityTaskBuilder()
		.ReadEntityIDs()
		.FilterAll({ SubtitleComponents->SubtitleData })
		.FilterAny({ BuiltInComponents->Tags.NeedsUnlink, BuiltInComponents->Tags.Finished })
		.Iterate_PerAllocation(&Linker->EntityManager, ReleaseCues);

	// Flushed here rather than left to the evaluation task: this runs ahead of the evaluation phase, so these stops
	// still precede any start for the same frame, and a frame whose evaluation task never runs still clears the display.
	FlushPendingCues();
}

void UMovieSceneSubtitlesSystem::StopAllQueuedCues()
{
	for (const TPair<FSubtitleAssetData, int32>& QueuedCue : QueuedCueRefCounts)
	{
		FSubtitlesAndClosedCaptionsDelegates::StopSubtitle.ExecuteIfBound(QueuedCue.Key);
	}

	QueuedCuesByEntity.Empty();
	QueuedCueRefCounts.Empty();
	PendingStops.Empty();
	PendingStarts.Empty();
}
