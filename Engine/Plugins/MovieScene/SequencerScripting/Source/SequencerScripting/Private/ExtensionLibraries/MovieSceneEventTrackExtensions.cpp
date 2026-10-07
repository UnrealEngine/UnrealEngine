// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExtensionLibraries/MovieSceneEventTrackExtensions.h"
#include "Tracks/MovieSceneEventTrack.h"
#include "Sections/MovieSceneEventRepeaterSection.h"
#include "Sections/MovieSceneEventTriggerSection.h"
#include "SequencerScriptingAccess.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneEventTrackExtensions)

UMovieSceneEventRepeaterSection* UMovieSceneEventTrackExtensions::AddEventRepeaterSection(UMovieSceneEventTrack* Track)
{
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Track, true, TEXT("Cannot call AddEventRepeaterSection on a null track")))
	{
		return nullptr;
	}

	UMovieSceneEventRepeaterSection* NewSection = NewObject<UMovieSceneEventRepeaterSection>(Track, NAME_None, RF_Transactional);

	if (NewSection)
	{
		Track->Modify();

		Track->UMovieSceneTrack::AddSection(*NewSection);
	}

	return NewSection;
}

UMovieSceneEventTriggerSection* UMovieSceneEventTrackExtensions::AddEventTriggerSection(UMovieSceneEventTrack* Track)
{
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Track, true, TEXT("Cannot call AddEventTriggerSection on a null track")))
	{
		return nullptr;
	}

	UMovieSceneEventTriggerSection* NewSection = NewObject<UMovieSceneEventTriggerSection>(Track, NAME_None, RF_Transactional);

	if (NewSection)
	{
		Track->Modify();

		Track->UMovieSceneTrack::AddSection(*NewSection);
	}

	return NewSection;
}

