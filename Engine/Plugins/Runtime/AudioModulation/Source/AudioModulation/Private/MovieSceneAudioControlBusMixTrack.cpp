// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAudioControlBusMixTrack.h"

#include "Decorations/MovieSceneSectionAnchorsDecoration.h"
#include "MovieScene.h"
#include "MovieSceneAudioControlBusMixSection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneAudioControlBusMixTrack)

UMovieSceneAudioControlBusMixTrack::UMovieSceneAudioControlBusMixTrack(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

UMovieSceneSection* UMovieSceneAudioControlBusMixTrack::AddNewControlBusMix(USoundControlBusMix* BusMix, FFrameNumber Time, int32 RowIndex)
{
	check(BusMix);

	// add the section
	UMovieSceneAudioControlBusMixSection* NewSection = Cast<UMovieSceneAudioControlBusMixSection>(CreateNewSection());

	NewSection->SetMixBus(BusMix);
	FFrameRate FrameRate = GetTypedOuter<UMovieScene>()->GetTickResolution();
	const float DefaultDuration = 5.0f * FrameRate.AsDecimal();
	NewSection->InitialPlacementOnRow(MixSections, Time, DefaultDuration, RowIndex);
	MixSections.Add(NewSection);

#if WITH_EDITORONLY_DATA
	SetTrackRowDisplayName(FText::FromName(BusMix->GetFName()), NewSection->GetRowIndex());
#endif

	return NewSection;
}

bool UMovieSceneAudioControlBusMixTrack::SupportsType(TSubclassOf<UMovieSceneSection> SectionClass) const
{
	return SectionClass == UMovieSceneAudioControlBusMixSection::StaticClass();
}

void UMovieSceneAudioControlBusMixTrack::RemoveAllAnimationData()
{
	MixSections.Empty();
}

bool UMovieSceneAudioControlBusMixTrack::HasSection(const UMovieSceneSection& Section) const
{
	return MixSections.Contains(&Section);
}

void UMovieSceneAudioControlBusMixTrack::AddSection(UMovieSceneSection& Section)
{
	MixSections.Add(&Section);
}

void UMovieSceneAudioControlBusMixTrack::RemoveSection(UMovieSceneSection& Section)
{
	MixSections.Remove(&Section);
}

void UMovieSceneAudioControlBusMixTrack::RemoveSectionAt(int32 SectionIndex)
{
	if (SectionIndex >= 0 && SectionIndex < MixSections.Num())
	{
		MixSections.RemoveAt(SectionIndex);
	}
}

bool UMovieSceneAudioControlBusMixTrack::IsEmpty() const
{
	return MixSections.IsEmpty();
}

const TArray<UMovieSceneSection*>& UMovieSceneAudioControlBusMixTrack::GetAllSections() const
{
	return MixSections;
}

bool UMovieSceneAudioControlBusMixTrack::SupportsMultipleRows() const
{
	return true;
}

UMovieSceneSection* UMovieSceneAudioControlBusMixTrack::CreateNewSection()
{
	return NewObject<UMovieSceneAudioControlBusMixSection>(this, NAME_None, RF_Transactional);
}

void UMovieSceneAudioControlBusMixTrack::GetCompatibleUserDecorationsImpl(TSet<UClass*>& OutClasses) const
{
	OutClasses.Add(UMovieSceneSectionAnchorsDecoration::StaticClass());
}
