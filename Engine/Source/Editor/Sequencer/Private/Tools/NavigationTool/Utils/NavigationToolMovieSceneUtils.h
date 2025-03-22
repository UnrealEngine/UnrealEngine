// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"

class ISequencer;
class UMovieSceneSequence;
class UMovieSceneSubSection;

namespace UE::Sequencer::NavigationTool
{

/**  */
UMovieSceneSubSection* FindSequenceSubSection(ISequencer& InSequencer, UMovieSceneSequence* const InSequence);

/**  */
bool IsGloballyMarkedFramesForSequence(UMovieSceneSequence* const InSequence);

/**  */
void ShowGloballyMarkedFramesForSequence(ISequencer& InSequencer
	, UMovieSceneSequence* const InSequence
	, const bool bInVisible);

/**  */
void ModifySequenceAndMovieScene(UMovieSceneSequence* const InSequence);

/**  */
void GetSequenceSubSections(UMovieSceneSequence* const InSequence, TArray<UMovieSceneSubSection*>& OutSubSections);

}
