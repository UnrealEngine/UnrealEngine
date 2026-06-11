// Copyright Epic Games, Inc. All Rights Reserved.

#include "Systems/MovieSceneVerseEventSystem.h"

#include "Algo/Sort.h"
#include "EntitySequencer.h"
#include "EntitySystem/MovieSceneEntitySystemLinker.h"
#include "EntitySystem/MovieSceneEntitySystemRunner.h"
#include "EntitySystem/MovieSceneEntitySystemTypes.h"
#include "EntitySystem/MovieSceneSharedPlaybackState.h"
#include "Evaluation/EventContextsPlaybackCapability.h"
#include "Evaluation/EventTriggerControlPlaybackCapability.h"
#include "Evaluation/SequenceDirectorPlaybackCapability.h"
#include "IMovieScenePlayer.h"
#include "Templates/Greater.h"
#include "VerseFunction.h"
#include "VerseVM/VVMExecutionContext.h"
#include "ULangUEUtils.h" // for FULangConversionUtils::FStringToULangStr()

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneVerseEventSystem)

#define LOCTEXT_NAMESPACE "MovieSceneVerseEventSystem"

UMovieSceneVerseEventSystem::UMovieSceneVerseEventSystem(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{
	Phase = UE::MovieScene::ESystemPhase::Finalization;
}

void UMovieSceneVerseEventSystem::OnRun(FSystemTaskPrerequisites& InPrerequisites, FSystemSubsequentTasks& Subsequents)
{
	if (HasEvents())
	{
		TSharedRef<FMovieSceneEntitySystemRunner> Runner = Linker->GetRunner();
		Runner->GetQueuedEventTriggers().AddUObject(this, &UMovieSceneVerseEventSystem::TriggerAllEvents);
	}
}

bool UMovieSceneVerseEventSystem::IsRelevantImpl(UMovieSceneEntitySystemLinker* InLinker) const
{
	return HasEvents();
}

void UMovieSceneVerseEventSystem::OnUnlink()
{
	if (!ensure(EventsByRoot.IsEmpty()))
	{
		EventsByRoot.Reset();
	}
}

void UMovieSceneVerseEventSystem::AddEvent(UE::MovieScene::FInstanceHandle RootInstance, const FMovieSceneVerseEventTriggerData& TriggerData)
{
	EventsByRoot.FindOrAdd(RootInstance).Add(TriggerData);
}

bool UMovieSceneVerseEventSystem::HasEvents() const
{
	return EventsByRoot.Num() > 0;
}

void UMovieSceneVerseEventSystem::TriggerAllEvents()
{
	using namespace UE::MovieScene;

	FInstanceRegistry* InstanceRegistry = Linker->GetInstanceRegistry();

	// Group events to trigger in batches tied to a given sequence hierarchy.
	struct FTriggerBatch
	{
		FTriggerBatch(TSharedRef<const FSharedPlaybackState> InSharedPlaybackState) : SharedPlaybackState(InSharedPlaybackState) {}
		TArray<FMovieSceneVerseEventTriggerData> Triggers;
		TSharedRef<const FSharedPlaybackState> SharedPlaybackState;
	};
	TArray<FTriggerBatch> TriggerBatches;

	for (TPair<FInstanceHandle, TArray<FMovieSceneVerseEventTriggerData>>& Pair : EventsByRoot)
	{
		const FSequenceInstance& RootInstance = InstanceRegistry->GetInstance(Pair.Key);
		TSharedRef<const FSharedPlaybackState> SharedPlaybackState = RootInstance.GetSharedPlaybackState();

		if (RootInstance.GetContext().GetDirection() == EPlayDirection::Forwards)
		{
			Algo::SortBy(Pair.Value, &FMovieSceneVerseEventTriggerData::RootTime);
		}
		else
		{
			Algo::SortBy(Pair.Value, &FMovieSceneVerseEventTriggerData::RootTime, TGreater<>());
		}

		FTriggerBatch& TriggerBatch = TriggerBatches.Emplace_GetRef(SharedPlaybackState);
		TriggerBatch.Triggers = Pair.Value;
	}

	// Clear the event list in case there's re-entrancy, and then trigger our prepared batches.
	EventsByRoot.Empty();

	for (const FTriggerBatch& TriggerBatch : TriggerBatches)
	{
		TriggerEvents(TriggerBatch.Triggers, TriggerBatch.SharedPlaybackState);
	}
}

void UMovieSceneVerseEventSystem::TriggerEvents(TArrayView<const FMovieSceneVerseEventTriggerData> TriggerDatas, TSharedRef<const FSharedPlaybackState> SharedPlaybackState)
{
	using namespace UE::MovieScene;

	UObject* PlaybackContext = SharedPlaybackState->GetPlaybackContext();
	UWorld* World = PlaybackContext ? PlaybackContext->GetWorld() : nullptr;
	const bool bIsServer = (World && World->GetNetMode() != ENetMode::NM_Client);
#if WITH_EDITOR
	const bool bIsGameWorld = World && World->IsGameWorld();
#endif // WITH_EDITOR

	TSharedRef<verse::FContentScope> ContentScope = verse::MakeContentScope(PlaybackContext);

	for (const FMovieSceneVerseEventTriggerData& TriggerData : TriggerDatas)
	{
		TArrayView<TWeakObjectPtr<>> BoundObjects = SharedPlaybackState->FindBoundObjects(TriggerData.ObjectBindingID, TriggerData.SequenceID);
		if (BoundObjects.IsEmpty())
		{
			continue;
		}

		const FMovieSceneVerseEventPayload& Payload = TriggerData.Payload;

		if (!bIsServer)
		{
			UE_LOGF(LogEntitySequencer, Verbose, "Not triggering Verse event '%ls' on the client.", *Payload.EventDisplayName.ToString());
			continue;
		}
#if WITH_EDITOR
		if (!bIsGameWorld)
		{
			UE_LOGF(LogEntitySequencer, Verbose, "Not triggering Verse event '%ls' in editor.", *Payload.EventDisplayName.ToString());
			continue;
		}
#endif // WITH_EDITOR

		for (TWeakObjectPtr<> WeakBoundObject : BoundObjects)
		{
			UObject* BoundObject = WeakBoundObject.Get();
			if (!BoundObject)
			{
				continue;
			}

			// Check that we're calling the function we think we are.
			UClass* BoundObjectClass = BoundObject->GetClass();
			if (Payload.EventOwnerClass && 
					(!BoundObjectClass || !BoundObjectClass->IsChildOf(Payload.EventOwnerClass)))
			{
				UE_LOGF(LogEntitySequencer, Verbose, "Not triggering Verse event '%ls' on '%ls' because it's a '%ls', unrelated to expected class '%ls'.", 
						*Payload.EventDisplayName.ToString(),
						*GetNameSafe(BoundObject),
						*GetNameSafe(BoundObjectClass),
						*GetNameSafe(Payload.EventOwnerClass));
				continue;
			}

#if WITH_VERSE_BPVM
			FName FuncName = Payload.EventMangledName;
#else
			uLang::CUTF8String FuncNameStr = FULangConversionUtils::FNameToULangStr(Payload.EventMangledName);
			FUtf8StringView FuncName(FULangConversionUtils::ULangStringViewToFUtf8StringView(FuncNameStr));
#endif

			verse::FContentScopeGuard ContentScopeGuard(ContentScope);
			verse::FExecutionContext ExecutionContext(verse::FExecutionContext::GetActiveContext());
			FVerseFunction BaseVerseFunc(ExecutionContext, BoundObject, FuncName);
			TVerseFunction<void()> VerseFunc(BaseVerseFunc);
			VerseFunc(ExecutionContext);
		}
	}

	verse::FContentScopeGuard::ScheduleTerminateContentScope(ContentScope);
}

#undef LOCTEXT_NAMESPACE

