// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblySchemaSequencerUtilities.h"

#include "CineCameraActor.h"
#include "ISequencer.h"
#include "Sections/MovieSceneSubSection.h"
#include "SequencerUtilities.h"

void FCineAssemblySchemaSequencerUtilities::CreateCamera(TSharedRef<ISequencer> Sequencer)
{
	// Create the new cine camera actor, but do not spawn it in the world
	ACineCameraActor* NewCamera = NewObject<ACineCameraActor>();

	// Add a new spawnable binding to the sequence for the new cine camera
	UE::Sequencer::FCreateBindingParams Params;
	Params.bAllowCustomBinding = true;
	Params.bSpawnable = true;
	Params.bSetupDefaults = true;
	Params.BindingNameOverride = TEXT("CineCameraActor");

	FSequencerUtilities::CreateBinding(Sequencer, *NewCamera, Params);
}

void FCineAssemblySchemaSequencerUtilities::ReplaceSubSequence(UMovieSceneSubSection* InSubSection, UMovieSceneSequence* InSequence)
{
	if (InSubSection)
	{
		const bool bIsLocked = InSubSection->IsLocked();
		InSubSection->SetIsLocked(false);
		InSubSection->SetSequence(InSequence);
		InSubSection->SetIsLocked(bIsLocked);
	}
}
