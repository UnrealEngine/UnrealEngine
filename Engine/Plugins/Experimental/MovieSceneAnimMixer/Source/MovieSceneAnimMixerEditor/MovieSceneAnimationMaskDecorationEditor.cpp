// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAnimationMaskDecorationEditor.h"

#include "MovieSceneAnimationMaskDecoration.h"

namespace UE::Sequencer
{
	UClass* FMovieSceneAnimationMaskDecorationEditor::GetDecorationClass() const
	{
		return UMovieSceneAnimationMaskDecoration::StaticClass();
	}

	TSharedPtr<ISequencerSection> FMovieSceneAnimationMaskDecorationEditor::MakeSectionInterface(UMovieSceneSection& Section, UMovieSceneTrack& OwningTrack, FGuid ObjectBinding)
	{
		return MakeShared<FAnimMixerMaskSection>(Section);
	}
}
