// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExtensionLibraries/MovieSceneTrackExtensions.h"
#include "MovieSceneNameableTrack.h"
#include "MovieSceneSection.h"
#include "MovieSceneTrack.h"
#include "Tracks/MovieSceneVectorTrack.h"
#include "SequencerScriptingAccess.h"
#include "UObject/Stack.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneTrackExtensions)

void UMovieSceneTrackExtensions::SetDisplayName(UMovieSceneTrack* Track, const FText& InName)
{
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Track, true, TEXT("Cannot call SetDisplayName on a null track")))
	{
		return;
	}

	// An empty name restores the track's default display name.
	if (UMovieSceneNameableTrack* NameableTrack = Cast<UMovieSceneNameableTrack>(Track))
	{
#if WITH_EDITORONLY_DATA
		NameableTrack->Modify();
		NameableTrack->SetDisplayName(InName);
#endif
	}
}

FText UMovieSceneTrackExtensions::GetDisplayName(UMovieSceneTrack* Track)
{
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Track, false, TEXT("Cannot call GetDisplayName on a null track")))
	{
		return FText::GetEmpty();
	}

#if WITH_EDITORONLY_DATA
	return Track->GetDisplayName();
#else
	return FText::GetEmpty();
#endif
}

void UMovieSceneTrackExtensions::SetTrackRowDisplayName(UMovieSceneTrack* Track, const FText& InName, int32 RowIndex)
{
	if (!Track)
	{
		FFrame::KismetExecutionMessage(TEXT("Cannot call SetTrackRowDisplayName on a null track"), ELogVerbosity::Error);
		return;
	}

	if (UMovieSceneNameableTrack* NameableTrack = Cast<UMovieSceneNameableTrack>(Track))
	{
#if WITH_EDITORONLY_DATA
		NameableTrack->SetTrackRowDisplayName(InName, RowIndex);
#endif
	}
}

FText UMovieSceneTrackExtensions::GetTrackRowDisplayName(UMovieSceneTrack* Track, int32 RowIndex)
{
	if (!Track)
	{
		FFrame::KismetExecutionMessage(TEXT("Cannot call GetTrackRowDisplayName on a null track"), ELogVerbosity::Error);
		return FText::GetEmpty();
	}

#if WITH_EDITORONLY_DATA
	return Track->GetTrackRowDisplayName(RowIndex);
#else
	return FText::GetEmpty();
#endif
}

namespace
{
	/** Vector sections assert on a channel count outside 2-4, and a vector track created from script starts with none. */
	bool CanCreateVectorSection(const UMovieSceneTrack* Track)
	{
		int32 NumChannelsUsed = 0;
		if (const UMovieSceneFloatVectorTrack* FloatVectorTrack = Cast<UMovieSceneFloatVectorTrack>(Track))
		{
			NumChannelsUsed = FloatVectorTrack->GetNumChannelsUsed();
		}
		else if (const UMovieSceneDoubleVectorTrack* DoubleVectorTrack = Cast<UMovieSceneDoubleVectorTrack>(Track))
		{
			NumChannelsUsed = DoubleVectorTrack->GetNumChannelsUsed();
		}
		else
		{
			return true;
		}
		return NumChannelsUsed >= 2 && NumChannelsUsed <= 4;
	}
}

UMovieSceneSection* UMovieSceneTrackExtensions::AddSection(UMovieSceneTrack* Track)
{
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Track, true, TEXT("Cannot call AddSection on a null track")))
	{
		return nullptr;
	}

	if (!CanCreateVectorSection(Track))
	{
		UE::SequencerScripting::RaiseScriptingChannelError(TEXT("Call SetNumChannelsUsed (set_num_channels_used in Python) with 2, 3 or 4 on a vector track before adding a section"));
		return nullptr;
	}

	UMovieSceneSection* NewSection = Track->CreateNewSection();

	if (!NewSection)
	{
		UE::SequencerScripting::RaiseScriptingChannelError(TEXT("Failed to create a section for this track"));
		return nullptr;
	}

	Track->Modify();
	Track->AddSection(*NewSection);
	return NewSection;
}

TArray<UMovieSceneSection*> UMovieSceneTrackExtensions::GetSections(UMovieSceneTrack* Track)
{
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Track, false, TEXT("Cannot call GetSections on a null track")))
	{
		return TArray<UMovieSceneSection*>();
	}

	for (UMovieSceneSection* Section : Track->GetAllSections())
	{
		if (Section && !UE::SequencerScripting::CheckObjectAccessForScripting(Section, false, TEXT("Cannot access a null section")))
		{
			return {};
		}
	}
	return Track->GetAllSections();
}

void UMovieSceneTrackExtensions::RemoveSection(UMovieSceneTrack* Track, UMovieSceneSection* Section)
{
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Track, true, TEXT("Cannot call RemoveSection on a null track")))
	{
		return;
	}

	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Section, true, TEXT("Cannot call RemoveSection with a null section")))
	{
		return;
	}
	if (Section->GetOuter() != Track)
	{
		UE::SequencerScripting::RaiseScriptingChannelError(TEXT("Section does not belong to the given track"));
		return;
	}
	if (!Track->HasSection(*Section))
	{
		return;
	}

	Track->Modify();
	Track->RemoveSection(*Section);
}

int32 UMovieSceneTrackExtensions::GetSortingOrder(UMovieSceneTrack* Track) 
{ 
	if (!Track)
	{
		FFrame::KismetExecutionMessage(TEXT("Cannot call GetSortingOrder on a null track"), ELogVerbosity::Error);
		return -1;
	}

#if WITH_EDITORONLY_DATA
	return Track->GetSortingOrder(); 
#else
	return 0;
#endif
}
 
void UMovieSceneTrackExtensions::SetSortingOrder(UMovieSceneTrack* Track, int32 SortingOrder) 
{
	if (!Track)
	{
		FFrame::KismetExecutionMessage(TEXT("Cannot call SetSortingOrder on a null track"), ELogVerbosity::Error);
		return;
	}

#if WITH_EDITORONLY_DATA
	Track->SetSortingOrder(SortingOrder); 
#endif
}

FColor UMovieSceneTrackExtensions::GetColorTint(UMovieSceneTrack* Track) 
{ 
	if (!Track)
	{
		FFrame::KismetExecutionMessage(TEXT("Cannot call GetColorTint on a null track"), ELogVerbosity::Error);
		return FColor();
	}

#if WITH_EDITORONLY_DATA
	return Track->GetColorTint(); 
#else
	return FColor();
#endif
}

void UMovieSceneTrackExtensions::SetColorTint(UMovieSceneTrack* Track, const FColor& ColorTint) 
{ 
	if (!Track)
	{
		FFrame::KismetExecutionMessage(TEXT("Cannot call SetColorTint on a null track"), ELogVerbosity::Error);
		return;
	}

#if WITH_EDITORONLY_DATA
	Track->SetColorTint(ColorTint); 
#endif
}

UMovieSceneSection* UMovieSceneTrackExtensions::GetSectionToKey(UMovieSceneTrack* Track) 
{ 
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Track, false, TEXT("Cannot call GetSectionToKey on a null track")))
	{
		return nullptr;
	}

	return Track->GetSectionToKey(); 
}

void UMovieSceneTrackExtensions::SetSectionToKey(UMovieSceneTrack* Track, UMovieSceneSection* Section) 
{ 
	if (!Track)
	{
		FFrame::KismetExecutionMessage(TEXT("Cannot call SetSectionToKey on a null track"), ELogVerbosity::Error);
		return;
	}

	Track->SetSectionToKey(Section); 
}

bool UMovieSceneTrackExtensions::IsDeactivated(UMovieSceneTrack* Track)
{
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Track, false, TEXT("Cannot call IsDeactivated on a null track")))
	{
		return false;
	}

	return Track->IsEvalDisabled(/*bInCheckLocal=*/false);
}

bool UMovieSceneTrackExtensions::IsRowDeactivated(UMovieSceneTrack* Track, int32 RowIndex)
{
	if (!UE::SequencerScripting::CheckObjectAccessForScripting(Track, false, TEXT("Cannot call IsRowDeactivated on a null track")))
	{
		return false;
	}

	if (RowIndex < 0 || RowIndex > Track->GetMaxRowIndex())
	{
		UE::SequencerScripting::RaiseScriptingChannelError(TEXT("IsRowDeactivated: the track has no row at the given index"));
		return false;
	}

	return Track->IsRowEvalDisabled(RowIndex, /*bInCheckLocal=*/false);
}
