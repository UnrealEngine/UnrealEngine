// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseEventEndpoints.h"

#include "MovieScene.h"
#include "MovieSceneCommonHelpers.h"
#include "MovieSceneSequence.h"
#include "MovieSceneTrack.h"
#include "Sections/MovieSceneVerseEventSection.h"

namespace UE::EntitySequencerEditor
{
	UClass* GetBoundObjectClass(const UMovieSceneVerseEventSection& Section)
	{
		UMovieSceneSequence* Sequence = Section.GetTypedOuter<UMovieSceneSequence>();
		UMovieScene* MovieScene = Sequence ? Sequence->GetMovieScene() : nullptr;
		const UMovieSceneTrack* Track = Section.GetTypedOuter<UMovieSceneTrack>();
		if (!MovieScene || !Track)
		{
			return nullptr;
		}

		FGuid ObjectBindingID;
		if (!MovieScene->FindTrackBinding(*Track, ObjectBindingID))
		{
			return nullptr;
		}

		return const_cast<UClass*>(MovieSceneHelpers::GetBoundObjectClass(Sequence, ObjectBindingID));
	}

	void ForEachVerseEventEndpoint(UVerseClass& VerseClass, TFunctionRef<bool(const FVerseFunctionDescriptor&)> Callback)
	{
		VerseClass.ForEachVerseFunction(
			[&VerseClass, Callback](FVerseFunctionDescriptor FuncDesc)
			{
				if (VerseClass.CanMemberFunctionBeCalledFromGameplaySystems(FuncDesc.DisplayName))
				{
					return Callback(FuncDesc);
				}
				return true;
			});
	}

	FMovieSceneVerseEventPayload MakeVerseEventPayload(const FVerseFunctionDescriptor& FuncDesc)
	{
		FMovieSceneVerseEventPayload Payload;
		Payload.EventDisplayName = FuncDesc.DisplayName;
		Payload.EventMangledName = FuncDesc.UEName;
		Payload.EventOwnerClass = FuncDesc.Function ? FuncDesc.Function->GetTypedOuter<UVerseClass>() : nullptr;
		return Payload;
	}
}
