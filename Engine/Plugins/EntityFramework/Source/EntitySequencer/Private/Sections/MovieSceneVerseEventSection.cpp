// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sections/MovieSceneVerseEventSection.h"

#include "Channels/MovieSceneChannelProxy.h"
#include "EntitySystem/MovieSceneEntityBuilder.h"
#include "EntitySystem/MovieSceneEntitySystemLinker.h"
#include "EntitySystem/MovieSceneInstanceRegistry.h"
#include "Evaluation/MovieScenePlayback.h"
#include "Systems/MovieSceneVerseEventSystem.h"
#include "Tracks/MovieSceneVerseEventTrack.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneVerseEventSection)

UMovieSceneVerseEventSection::UMovieSceneVerseEventSection()
{
	bSupportsInfiniteRange = true;
	SetRange(TRange<FFrameNumber>::All());

#if WITH_EDITOR
	ChannelProxy = MakeShared<FMovieSceneChannelProxy>(EventChannel, FMovieSceneChannelMetaData());
#else
	ChannelProxy = MakeShared<FMovieSceneChannelProxy>(EventChannel);
#endif
}

bool UMovieSceneVerseEventSection::PopulateEvaluationFieldImpl(const TRange<FFrameNumber>& EffectiveRange, const FMovieSceneEvaluationFieldEntityMetaData& InMetaData, FMovieSceneEntityComponentFieldBuilder* OutFieldBuilder)
{
	const int32 MetaDataIndex = OutFieldBuilder->AddMetaData(InMetaData);

	TArrayView<const FFrameNumber> Times = EventChannel.GetData().GetTimes();
	for (int32 Index = 0; Index < Times.Num(); ++Index)
	{
		if (EffectiveRange.Contains(Times[Index]))
		{
			TRange<FFrameNumber> Range(Times[Index]);
			OutFieldBuilder->AddOneShotEntity(Range, this, Index, MetaDataIndex);
		}
	}

	return true;
}

void UMovieSceneVerseEventSection::ImportEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity)
{
	using namespace UE::MovieScene;

	const int32 EventIndex = static_cast<int32>(Params.EntityID);

	TArrayView<const FFrameNumber> Times  = EventChannel.GetData().GetTimes();
	TArrayView<const FMovieSceneVerseEventPayload> Events = EventChannel.GetData().GetValues();
	if (!ensureMsgf(Events.IsValidIndex(EventIndex), TEXT("Attempting to import an event entity for an invalid index (Index: %d, Num: %d)"), EventIndex, Events.Num()))
	{
		return;
	}

	if (Events[EventIndex].EventMangledName.IsNone())
	{
		return;
	}

	UMovieSceneVerseEventTrack* EventTrack = GetTypedOuter<UMovieSceneVerseEventTrack>();
	const FSequenceInstance& ThisInstance = EntityLinker->GetInstanceRegistry()->GetInstance(Params.Sequence.InstanceHandle);
	FMovieSceneContext Context = ThisInstance.GetContext();

	// Don't allow events to fire when playback is in a stopped state. This can occur when stopping 
	// playback and returning the current position to the start of playback. It's not desireable to have 
	// all the events from the last playback position to the start of playback be fired.
	if (Context.GetStatus() == EMovieScenePlayerStatus::Stopped || Context.IsSilent())
	{
		return;
	}

	TOptional<FFrameTime> RootTime = Context.GetSequenceToRootSequenceTransform().TryTransformTime(Times[EventIndex]);
	if (!RootTime)
	{
		return;
	}

	FMovieSceneVerseEventTriggerData TriggerData = {
		Events[EventIndex],
		Params.GetObjectBindingID(),
		ThisInstance.GetSequenceID(),
		RootTime.GetValue()
	};

	UMovieSceneVerseEventSystem* EventSystem = EntityLinker->LinkSystem<UMovieSceneVerseEventSystem>();
	check(EventSystem);
	EventSystem->AddEvent(ThisInstance.GetRootInstanceHandle(), TriggerData);
}

