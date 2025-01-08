// Copyright Epic Games, Inc. All Rights Reserved.

#include "Filters/SequencerTrackFilterBase.h"
#include "Filters/SequencerFilterBar.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "MovieSceneSequence.h"
#include "MVVM/ViewModelPtr.h"

using namespace UE::Sequencer;

FSequencerTrackFilter::FSequencerTrackFilter(ISequencerTrackFilters& InOutFilterInterface, TSharedPtr<FFilterCategory>&& InCategory)
	: FSequencerFilterBase<FSequencerTrackFilterType>(InOutFilterInterface, MoveTemp(InCategory))
{
}

bool FSequencerTrackFilter::SupportsSequence(UMovieSceneSequence* const InSequence) const
{
	return SupportsLevelSequence(InSequence);
}

ISequencerTrackFilters& FSequencerTrackFilter::GetFilterInterface() const
{
	return static_cast<ISequencerTrackFilters&>(FilterInterface);
}

UMovieSceneSequence* FSequencerTrackFilter::GetFocusedMovieSceneSequence() const
{
	return GetSequencer().GetFocusedMovieSceneSequence();
}

UMovieScene* FSequencerTrackFilter::GetFocusedGetMovieScene() const
{
	const UMovieSceneSequence* const FocusedMovieSceneSequence = GetFocusedMovieSceneSequence();
	return IsValid(FocusedMovieSceneSequence) ? FocusedMovieSceneSequence->GetMovieScene() : nullptr;
}

bool FSequencerTrackFilter::SupportsLevelSequence(UMovieSceneSequence* const InSequence)
{
	const UClass* const LevelSequenceClass = ULevelSequence::StaticClass();
	return IsValid(InSequence)
		&& IsValid(LevelSequenceClass)
		&& InSequence->GetClass()->IsChildOf(LevelSequenceClass);
}

bool FSequencerTrackFilter::SupportsUMGSequence(UMovieSceneSequence* const InSequence)
{
	static UClass* const WidgetAnimationClass = FindObject<UClass>(nullptr, TEXT("/Script/UMG.WidgetAnimation"), true);
	return IsValid(InSequence)
		&& IsValid(WidgetAnimationClass)
		&& InSequence->GetClass()->IsChildOf(WidgetAnimationClass);
}
