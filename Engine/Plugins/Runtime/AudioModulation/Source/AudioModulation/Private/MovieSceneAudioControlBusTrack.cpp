// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAudioControlBusTrack.h"

#include "Decorations/MovieSceneSectionAnchorsDecoration.h"
#include "MovieScene.h"
#include "MovieSceneAudioControlBusSection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneAudioControlBusTrack)

UMovieSceneAudioControlBusTrack::UMovieSceneAudioControlBusTrack(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

UMovieSceneSection* UMovieSceneAudioControlBusTrack::AddNewControlBus(USoundModulatorBase* Bus, FFrameNumber Time, int32 RowIndex)
{
	check(Bus);

	// add the section
	UMovieSceneAudioControlBusSection* NewSection = Cast<UMovieSceneAudioControlBusSection>(CreateNewSection());

	NewSection->SetBus(Bus);
	FFrameRate FrameRate = GetTypedOuter<UMovieScene>()->GetTickResolution();
	const float DefaultDuration = 5.0f * FrameRate.AsDecimal();
	NewSection->InitialPlacementOnRow(AudioSections, Time, DefaultDuration, RowIndex);
	AudioSections.Add(NewSection);

#if WITH_EDITORONLY_DATA
	SetTrackRowDisplayName(FText::FromName(Bus->GetFName()), NewSection->GetRowIndex());
#endif

	return NewSection;
}

bool UMovieSceneAudioControlBusTrack::SupportsType(TSubclassOf<UMovieSceneSection> SectionClass) const
{
	return SectionClass == UMovieSceneAudioControlBusSection::StaticClass();
}

void UMovieSceneAudioControlBusTrack::RemoveAllAnimationData()
{
	AudioSections.Empty();
}

bool UMovieSceneAudioControlBusTrack::HasSection(const UMovieSceneSection& Section) const
{
	return AudioSections.Contains(&Section);
}

void UMovieSceneAudioControlBusTrack::AddSection(UMovieSceneSection& Section)
{
	AudioSections.Add(&Section);
}

void UMovieSceneAudioControlBusTrack::RemoveSection(UMovieSceneSection& Section)
{
	AudioSections.Remove(&Section);
}

void UMovieSceneAudioControlBusTrack::RemoveSectionAt(int32 SectionIndex)
{
	AudioSections.RemoveAt(SectionIndex);
}

bool UMovieSceneAudioControlBusTrack::IsEmpty() const
{
	return AudioSections.IsEmpty();
}

const TArray<UMovieSceneSection*>& UMovieSceneAudioControlBusTrack::GetAllSections() const
{
	return AudioSections;
}

bool UMovieSceneAudioControlBusTrack::SupportsMultipleRows() const
{
	return true;
}

UMovieSceneSection* UMovieSceneAudioControlBusTrack::CreateNewSection()
{
	return NewObject<UMovieSceneAudioControlBusSection>(this, NAME_None, RF_Transactional);
}

void UMovieSceneAudioControlBusTrack::GetCompatibleUserDecorationsImpl(TSet<UClass*>& OutClasses) const
{
	OutClasses.Add(UMovieSceneSectionAnchorsDecoration::StaticClass());
}
