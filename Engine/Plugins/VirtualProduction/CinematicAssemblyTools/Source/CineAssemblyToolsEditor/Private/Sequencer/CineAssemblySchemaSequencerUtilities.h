// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class ISequencer;
class UMovieSceneSequence;
class UMovieSceneSubSection;

/** Utility functions for the custom Sequencer used by the Cine Assembly Schema */
struct FCineAssemblySchemaSequencerUtilities
{
public:
	/** Create a new spawnable camera binding without actually spawning a camera */
	static void CreateCamera(TSharedRef<ISequencer> Sequencer);

	/** 
	 * Replace the Sequence in the input SubSection with the input Sequence
	 * If needed, the SubSection will be first unlocked to ensure the assignment is succesful, and then its original lock status is restored.
	 */
	static void ReplaceSubSequence(UMovieSceneSubSection* InSubSection, UMovieSceneSequence* InSequence);
};
