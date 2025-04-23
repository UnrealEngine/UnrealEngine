// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationToolMovieSceneUtils.h"
#include "ISequencer.h"
#include "Misc/FrameTime.h"
#include "MovieScene.h"
#include "Sections/MovieSceneSubSection.h"
#include "Sequencer.h"
#include "SequencerUtilities.h"

namespace UE::Sequencer::NavigationTool
{

FFrameTime ConvertToDisplayRateTime(const UMovieSceneSequence& InSequence, const FFrameTime& InTime)
{
	UMovieScene* const MovieScene = InSequence.GetMovieScene();
	if (IsValid(MovieScene))
	{
		return ConvertFrameTime(InTime
			, MovieScene->GetTickResolution()
			, MovieScene->GetDisplayRate());
	}
	return 0;
}

FFrameTime ConvertToTickResolutionTime(const UMovieSceneSequence& InSequence, const FFrameTime& InTime)
{
	UMovieScene* const MovieScene = InSequence.GetMovieScene();
	if (IsValid(MovieScene))
	{
		return ConvertFrameTime(InTime
			, MovieScene->GetDisplayRate()
			, MovieScene->GetTickResolution());
	}
	return 0;
}

UMovieSceneSubSection* FindSequenceSubSection(ISequencer& InSequencer, UMovieSceneSequence* const InSequence)
{
	FMovieSceneEvaluationState* const EvaluationState = InSequencer.GetEvaluationState();
	if (!EvaluationState)
	{
		return nullptr;
	}

	FMovieSceneSequenceIDRef SequenceID = EvaluationState->FindSequenceId(InSequence);

	return InSequencer.FindSubSection(SequenceID);
}

bool IsGloballyMarkedFramesForSequence(UMovieSceneSequence* const InSequence)
{
	if (!IsValid(InSequence))
	{
		return false;
	}

	const UMovieScene* const MovieScene = InSequence->GetMovieScene();
	if (!IsValid(MovieScene))
	{
		return false;
	}

	return MovieScene->GetGloballyShowMarkedFrames();
}

void ShowGloballyMarkedFramesForSequence(ISequencer& InSequencer, UMovieSceneSequence* const InSequence, const bool bInVisible)
{
	if (!IsValid(InSequence))
	{
		return;
	}

	UMovieScene* const MovieScene = InSequence->GetMovieScene();
	if (!IsValid(MovieScene))
	{
		return;
	}

	if (MovieScene->IsReadOnly())
	{
		FSequencerUtilities::ShowReadOnlyError();
		return;
	}

	InSequence->Modify();
	MovieScene->Modify();

	MovieScene->SetGloballyShowMarkedFrames(bInVisible);

	if (FSequencer* const Sequencer = static_cast<FSequencer*>(&InSequencer))
	{
		Sequencer->InvalidateGlobalMarkedFramesCache();
	}
}

void ModifySequenceAndMovieScene(UMovieSceneSequence* const InSequence)
{
	if (!IsValid(InSequence))
	{
		return;
	}

	UMovieScene* const MovieScene = InSequence->GetMovieScene();
	if (!IsValid(MovieScene))
	{
		return;
	}

	InSequence->Modify();
	MovieScene->Modify();
}

void GetSequenceSubSections(UMovieSceneSequence* const InSequence, TArray<UMovieSceneSubSection*>& OutSubSections)
{
	if (!IsValid(InSequence))
	{
		return;
	}

	const UMovieScene* const MovieScene = InSequence->GetMovieScene();
	if (!IsValid(MovieScene))
	{
		return;
	}

	for (UMovieSceneSection* const Section : MovieScene->GetAllSections())
	{
		UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(Section);
		if (IsValid(SubSection))
		{
			OutSubSections.Add(SubSection);
		}
	}
}

}
