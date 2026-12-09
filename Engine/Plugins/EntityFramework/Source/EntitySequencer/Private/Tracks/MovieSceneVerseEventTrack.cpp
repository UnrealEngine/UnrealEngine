// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tracks/MovieSceneVerseEventTrack.h"

#include "Sections/MovieSceneVerseEventSection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneVerseEventTrack)

#define LOCTEXT_NAMESPACE "MovieSceneVerseEventTrack"

UMovieSceneVerseEventTrack::UMovieSceneVerseEventTrack()
{
#if WITH_EDITORONLY_DATA
	TrackTint = FColor(41, 98, 41, 150);
#endif
}

void UMovieSceneVerseEventTrack::AddSection(UMovieSceneSection& Section)
{
	Sections.Add(&Section);
}

bool UMovieSceneVerseEventTrack::SupportsType(TSubclassOf<UMovieSceneSection> SectionClass) const
{
	return SectionClass == UMovieSceneVerseEventSection::StaticClass();
}

UMovieSceneSection* UMovieSceneVerseEventTrack::CreateNewSection()
{
	return NewObject<UMovieSceneVerseEventSection>(this, NAME_None, RF_Transactional);
}

const TArray<UMovieSceneSection*>& UMovieSceneVerseEventTrack::GetAllSections() const
{
	return Sections;
}

bool UMovieSceneVerseEventTrack::HasSection(const UMovieSceneSection& Section) const
{
	return Sections.Contains(&Section);
}

bool UMovieSceneVerseEventTrack::IsEmpty() const
{
	return (Sections.Num() == 0);
}

void UMovieSceneVerseEventTrack::RemoveAllAnimationData()
{
	NotifyAllSectionsRemoved();
	Sections.Empty();
}

void UMovieSceneVerseEventTrack::RemoveSection(UMovieSceneSection& Section)
{
	Sections.Remove(&Section);
}

void UMovieSceneVerseEventTrack::RemoveSectionAt(int32 SectionIndex)
{
	Sections.RemoveAt(SectionIndex);
}

void UMovieSceneVerseEventTrack::PopulateDeterminismData(FMovieSceneDeterminismData& OutData, const TRange<FFrameNumber>& Range) const
{
	OutData.bParentSequenceRequiresLowerFence = true;
	OutData.bParentSequenceRequiresUpperFence = true;
}

#if WITH_EDITORONLY_DATA

FText UMovieSceneVerseEventTrack::GetDefaultDisplayName() const
{ 
	return LOCTEXT("TrackName", "Events"); 
}

#endif

#undef LOCTEXT_NAMESPACE

