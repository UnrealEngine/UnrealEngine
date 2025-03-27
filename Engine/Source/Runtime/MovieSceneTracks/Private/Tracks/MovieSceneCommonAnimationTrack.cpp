// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tracks/MovieSceneCommonAnimationTrack.h"
#include "Sections/MovieSceneSkeletalAnimationSection.h"


UMovieSceneSection* UMovieSceneCommonAnimationTrack::CreateNewSection()
{
	return NewObject<UMovieSceneSkeletalAnimationSection>(this, NAME_None, RF_Transactional);
}

bool UMovieSceneCommonAnimationTrack::SupportsType(TSubclassOf<UMovieSceneSection> SectionClass) const
{
	return SectionClass == UMovieSceneSkeletalAnimationSection::StaticClass();
}

const TArray<UMovieSceneSection*>& UMovieSceneCommonAnimationTrack::GetAllSections() const
{
	return AnimationSections;
}

bool UMovieSceneCommonAnimationTrack::SupportsMultipleRows() const
{
	return true;
}

void UMovieSceneCommonAnimationTrack::RemoveAllAnimationData()
{
	AnimationSections.Empty();

}

bool UMovieSceneCommonAnimationTrack::HasSection(const UMovieSceneSection& Section) const
{
	return AnimationSections.Contains(&Section);
}

void UMovieSceneCommonAnimationTrack::AddSection(UMovieSceneSection& Section)
{
	AnimationSections.Add(&Section);
}

void UMovieSceneCommonAnimationTrack::RemoveSection(UMovieSceneSection& Section)
{
	AnimationSections.Remove(&Section);
}

void UMovieSceneCommonAnimationTrack::RemoveSectionAt(int32 SectionIndex)
{
	AnimationSections.RemoveAt(SectionIndex);
}

bool UMovieSceneCommonAnimationTrack::IsEmpty() const
{
	return AnimationSections.Num() == 0;
}