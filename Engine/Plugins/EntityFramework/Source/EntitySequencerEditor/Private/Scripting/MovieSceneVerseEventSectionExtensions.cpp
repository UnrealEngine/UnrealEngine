// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/MovieSceneVerseEventSectionExtensions.h"

#include "Channels/MovieSceneChannelProxy.h"
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "Sections/MovieSceneVerseEventSection.h"
#include "SequencerScriptingAccess.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneVerseEventSectionExtensions)

namespace UE::EntitySequencerEditor::Private
{
	bool CheckVerseEventKeyIndex(const UMovieSceneVerseEventSection& Section, int32 KeyIndex)
	{
		const int32 NumKeys = Section.GetEventChannel().GetNumKeys();
		if (KeyIndex < 0 || KeyIndex >= NumKeys)
		{
			UE::SequencerScripting::RaiseScriptingChannelError(FString::Printf(TEXT("Key index %d is out of range; the section has %d keys"), KeyIndex, NumKeys));
			return false;
		}
		return true;
	}
}

TArray<FMovieSceneScriptingVerseEndpoint> UMovieSceneVerseEventSectionExtensions::GetVerseEndpoints(UMovieSceneVerseEventSection* Section)
{
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Section, false, TEXT("A Verse event section is required")))
	{
		return {};
	}
	return UE::EntitySequencerEditor::GetVerseEventEndpoints(*Section);
}

TArray<FMovieSceneScriptingVerseEventKeyInfo> UMovieSceneVerseEventSectionExtensions::GetVerseEventKeys(UMovieSceneVerseEventSection* Section, EMovieSceneTimeUnit TimeUnit)
{
	TArray<FMovieSceneScriptingVerseEventKeyInfo> Keys;
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Section, false, TEXT("A Verse event section is required")))
	{
		return Keys;
	}

	const UMovieSceneSequence* Sequence = Section->GetTypedOuter<UMovieSceneSequence>();
	const UMovieScene* MovieScene = Sequence ? Sequence->GetMovieScene() : nullptr;
	if (!MovieScene)
	{
		UE::SequencerScripting::RaiseScriptingChannelError(TEXT("Section does not belong to a movie scene"));
		return Keys;
	}

	TMovieSceneChannelData<const FMovieSceneVerseEventPayload> ChannelData = Section->GetEventChannel().GetData();
	TArrayView<const FFrameNumber> Times = ChannelData.GetTimes();
	TArrayView<const FMovieSceneVerseEventPayload> Values = ChannelData.GetValues();
	for (int32 Index = 0; Index < Times.Num(); ++Index)
	{
		FMovieSceneScriptingVerseEventKeyInfo& Key = Keys.AddDefaulted_GetRef();
		Key.Time = TimeUnit == EMovieSceneTimeUnit::DisplayRate
			? FFrameRate::TransformTime(Times[Index], MovieScene->GetTickResolution(), MovieScene->GetDisplayRate())
			: FFrameTime(Times[Index]);
		Key.Endpoint = UE::EntitySequencerEditor::MakeScriptingVerseEndpoint(Values[Index]);
	}
	return Keys;
}

int32 UMovieSceneVerseEventSectionExtensions::AddVerseEventKey(UMovieSceneVerseEventSection* Section, FFrameNumber Time, FName EndpointName, EMovieSceneTimeUnit TimeUnit)
{
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Section, true, TEXT("A Verse event section is required")))
	{
		return INDEX_NONE;
	}

	TWeakObjectPtr<UMovieSceneSequence> Sequence = Section->GetTypedOuter<UMovieSceneSequence>();
	if (!UE::SequencerScripting::CheckScriptingChannelAccess(Sequence.Get(), Section, true))
	{
		return INDEX_NONE;
	}

	FMovieSceneVerseEventPayload Payload;
	if (!UE::EntitySequencerEditor::MakeVerseEventPayload(*Section, EndpointName, Payload))
	{
		return INDEX_NONE;
	}

	using FImpl = TMovieSceneScriptingChannel<FMovieSceneVerseEventChannel, UMovieSceneScriptingVerseEventKey, FMovieSceneVerseEventPayload>;
	TMovieSceneChannelHandle<FMovieSceneVerseEventChannel> ChannelHandle = Section->GetChannelProxy().MakeHandle<FMovieSceneVerseEventChannel>(0);
	const UMovieSceneScriptingVerseEventKey* Key = FImpl::AddKeyInChannel(ChannelHandle, Sequence, Section, Time, Payload, 0.f, TimeUnit, EMovieSceneKeyInterpolation::Auto);
	return Key ? Section->GetEventChannel().GetIndex(Key->KeyHandle) : INDEX_NONE;
}

void UMovieSceneVerseEventSectionExtensions::SetVerseEventKeyEndpoint(UMovieSceneVerseEventSection* Section, int32 KeyIndex, FName EndpointName)
{
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Section, true, TEXT("A Verse event section is required"))
		|| !UE::EntitySequencerEditor::Private::CheckVerseEventKeyIndex(*Section, KeyIndex))
	{
		return;
	}

	FMovieSceneVerseEventPayload Payload;
	if (!UE::EntitySequencerEditor::MakeVerseEventPayload(*Section, EndpointName, Payload))
	{
		return;
	}

	Section->Modify();
	Section->GetEventChannel().GetData().GetValues()[KeyIndex] = Payload;
}

void UMovieSceneVerseEventSectionExtensions::RemoveVerseEventKey(UMovieSceneVerseEventSection* Section, int32 KeyIndex)
{
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Section, true, TEXT("A Verse event section is required"))
		|| !UE::EntitySequencerEditor::Private::CheckVerseEventKeyIndex(*Section, KeyIndex))
	{
		return;
	}

	Section->Modify();
	Section->GetEventChannel().GetData().RemoveKey(KeyIndex);
}
