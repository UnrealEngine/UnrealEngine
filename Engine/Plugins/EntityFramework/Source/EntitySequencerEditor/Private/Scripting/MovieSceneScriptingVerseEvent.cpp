// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/MovieSceneScriptingVerseEvent.h"

#include "Sections/MovieSceneVerseEventSection.h"
#include "SequencerScriptingAccess.h"
#include "VerseEventEndpoints.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneScriptingVerseEvent)

namespace UE::EntitySequencerEditor
{
	TArray<FMovieSceneScriptingVerseEndpoint> GetVerseEventEndpoints(const UMovieSceneVerseEventSection& Section)
	{
		TArray<FMovieSceneScriptingVerseEndpoint> Endpoints;
		if (UVerseClass* VerseClass = Cast<UVerseClass>(GetBoundObjectClass(Section)))
		{
			ForEachVerseEventEndpoint(*VerseClass,
				[&Endpoints](const FVerseFunctionDescriptor& FuncDesc)
				{
					Endpoints.Add(MakeScriptingVerseEndpoint(MakeVerseEventPayload(FuncDesc)));
					return true;
				});
		}
		return Endpoints;
	}

	bool MakeVerseEventPayload(const UMovieSceneVerseEventSection& Section, FName EndpointName, FMovieSceneVerseEventPayload& OutPayload)
	{
		OutPayload = FMovieSceneVerseEventPayload();
		if (EndpointName.IsNone())
		{
			return true;
		}

		const TArray<FMovieSceneScriptingVerseEndpoint> Endpoints = GetVerseEventEndpoints(Section);
		const FMovieSceneScriptingVerseEndpoint* Match = Endpoints.FindByPredicate(
			[EndpointName](const FMovieSceneScriptingVerseEndpoint& Endpoint) { return Endpoint.DisplayName == EndpointName; });
		if (!Match)
		{
			Match = Endpoints.FindByPredicate(
				[EndpointName](const FMovieSceneScriptingVerseEndpoint& Endpoint) { return Endpoint.MangledName == EndpointName; });
		}

		if (!Match)
		{
			if (Endpoints.IsEmpty())
			{
				UE::SequencerScripting::RaiseScriptingChannelError(FString::Printf(
					TEXT("Cannot bind Verse endpoint '%s': the track is not bound to an object with a Verse class that has callable functions"),
					*EndpointName.ToString()));
			}
			else
			{
				TArray<FString> EndpointNames;
				for (const FMovieSceneScriptingVerseEndpoint& Endpoint : Endpoints)
				{
					EndpointNames.Add(Endpoint.DisplayName.ToString());
				}
				UE::SequencerScripting::RaiseScriptingChannelError(FString::Printf(
					TEXT("'%s' is not a Verse endpoint of the bound object. Available endpoints: %s"),
					*EndpointName.ToString(), *FString::Join(EndpointNames, TEXT(", "))));
			}
			return false;
		}

		OutPayload.EventDisplayName = Match->DisplayName;
		OutPayload.EventMangledName = Match->MangledName;
		OutPayload.EventOwnerClass = Match->OwnerClass;
		return true;
	}

	FMovieSceneScriptingVerseEndpoint MakeScriptingVerseEndpoint(const FMovieSceneVerseEventPayload& Payload)
	{
		FMovieSceneScriptingVerseEndpoint Endpoint;
		Endpoint.DisplayName = Payload.EventDisplayName;
		Endpoint.MangledName = Payload.EventMangledName;
		Endpoint.OwnerClass = Payload.EventOwnerClass;
		return Endpoint;
	}
}

FFrameTime UMovieSceneScriptingVerseEventKey::GetTime(EMovieSceneTimeUnit TimeUnit) const
{
	return GetTimeFromChannel(KeyHandle, OwningSequence, TimeUnit);
}

void UMovieSceneScriptingVerseEventKey::SetTime(const FFrameNumber& NewFrameNumber, float SubFrame, EMovieSceneTimeUnit TimeUnit)
{
	if (!CheckScriptingAccess(true))
	{
		return;
	}
	SetTimeInChannel(KeyHandle, OwningSequence, OwningSection, NewFrameNumber, TimeUnit, SubFrame);
}

FMovieSceneScriptingVerseEndpoint UMovieSceneScriptingVerseEventKey::GetEndpoint() const
{
	return UE::EntitySequencerEditor::MakeScriptingVerseEndpoint(GetValueFromChannel(KeyHandle));
}

void UMovieSceneScriptingVerseEventKey::SetEndpoint(FName EndpointName)
{
	if (!CheckScriptingAccess(true))
	{
		return;
	}

	const UMovieSceneVerseEventSection* Section = Cast<UMovieSceneVerseEventSection>(OwningSection.Get());
	if (!Section)
	{
		UE::SequencerScripting::RaiseScriptingChannelError(TEXT("The key does not belong to a Verse event section"));
		return;
	}

	FMovieSceneVerseEventPayload Payload;
	if (UE::EntitySequencerEditor::MakeVerseEventPayload(*Section, EndpointName, Payload))
	{
		SetValueInChannel(KeyHandle, OwningSection, Payload);
	}
}

UMovieSceneScriptingVerseEventKey* UMovieSceneScriptingVerseEventChannel::AddKey(const FFrameNumber& InTime, FName EndpointName, float SubFrame, EMovieSceneTimeUnit TimeUnit)
{
	if (!UE::SequencerScripting::CheckScriptingChannelAccess(OwningSequence.Get(), OwningSection.Get(), true))
	{
		return nullptr;
	}

	const UMovieSceneVerseEventSection* Section = Cast<UMovieSceneVerseEventSection>(OwningSection.Get());
	if (!Section)
	{
		UE::SequencerScripting::RaiseScriptingChannelError(TEXT("The channel does not belong to a Verse event section"));
		return nullptr;
	}

	FMovieSceneVerseEventPayload Payload;
	if (!UE::EntitySequencerEditor::MakeVerseEventPayload(*Section, EndpointName, Payload))
	{
		return nullptr;
	}

	return Impl::AddKeyInChannel(ChannelHandle, OwningSequence, OwningSection, InTime, Payload, SubFrame, TimeUnit, EMovieSceneKeyInterpolation::Auto);
}

void UMovieSceneScriptingVerseEventChannel::RemoveKey(UMovieSceneScriptingKey* Key)
{
	if (!UE::SequencerScripting::CheckScriptingChannelAccess(OwningSequence.Get(), OwningSection.Get(), true))
	{
		return;
	}
	Impl::RemoveKeyFromChannel(ChannelHandle, Key);
}

TArray<UMovieSceneScriptingKey*> UMovieSceneScriptingVerseEventChannel::GetKeys() const
{
	if (!UE::SequencerScripting::CheckScriptingChannelAccess(OwningSequence.Get(), OwningSection.Get(), false))
	{
		return {};
	}
	return Impl::GetKeysInChannel(ChannelHandle, OwningSequence, OwningSection);
}

TArray<UMovieSceneScriptingKey*> UMovieSceneScriptingVerseEventChannel::GetKeysByIndex(const TArray<int32>& Indices) const
{
	if (!UE::SequencerScripting::CheckScriptingChannelAccess(OwningSequence.Get(), OwningSection.Get(), false))
	{
		return {};
	}
	return Impl::GetKeysInChannelByIndex(ChannelHandle, OwningSequence, OwningSection, Indices);
}

void UMovieSceneScriptingVerseEventChannel::Transform(FFrameNumber OffsetFrame, double Scale, FFrameNumber PivotFrame, FSequencerScriptingRange ScriptingRange, EMovieSceneTimeUnit TimeUnit)
{
	if (!UE::SequencerScripting::CheckScriptingChannelAccess(OwningSequence.Get(), OwningSection.Get(), true))
	{
		return;
	}
	Impl::TransformKeysInChannel(ChannelHandle, OwningSequence, OwningSection, OffsetFrame, Scale, PivotFrame, ScriptingRange, TimeUnit);
}

TArray<FMovieSceneScriptingVerseEndpoint> UMovieSceneScriptingVerseEventChannel::GetAvailableEndpoints() const
{
	if (!UE::SequencerScripting::CheckScriptingChannelAccess(OwningSequence.Get(), OwningSection.Get(), false))
	{
		return {};
	}

	const UMovieSceneVerseEventSection* Section = Cast<UMovieSceneVerseEventSection>(OwningSection.Get());
	return Section ? UE::EntitySequencerEditor::GetVerseEventEndpoints(*Section) : TArray<FMovieSceneScriptingVerseEndpoint>();
}
