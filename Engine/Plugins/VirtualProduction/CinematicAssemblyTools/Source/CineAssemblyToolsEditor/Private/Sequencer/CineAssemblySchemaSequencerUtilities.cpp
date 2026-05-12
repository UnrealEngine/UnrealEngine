// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblySchemaSequencerUtilities.h"

#include "CineCameraActor.h"
#include "Editor.h"
#include "ISequencer.h"
#include "LevelSequenceEditorSubsystem.h"
#include "MovieScene.h"
#include "MovieScenePossessable.h"
#include "MovieSceneSequence.h"
#include "ScopedTransaction.h"
#include "Sections/MovieSceneSubSection.h"
#include "SequencerUtilities.h"

#define LOCTEXT_NAMESPACE "CineAssemblySchemaSequencerUtilities"

void FCineAssemblySchemaSequencerUtilities::CreateCamera(TSharedRef<ISequencer> Sequencer)
{
	const FScopedTransaction Transaction(LOCTEXT("CreateCameraTransaction", "Create Camera"));

	// Create the new cine camera actor, but do not spawn it in the world
	ACineCameraActor* NewCamera = NewObject<ACineCameraActor>();

	// Add a new spawnable binding to the sequence for the new cine camera
	UE::Sequencer::FCreateBindingParams Params;
	Params.bAllowCustomBinding = true;
	Params.bSpawnable = true;
	Params.bSetupDefaults = true;
	Params.BindingNameOverride = TEXT("CineCameraActor");

	const FGuid NewCameraID = FSequencerUtilities::CreateBinding(Sequencer, *NewCamera, Params);

	UMovieSceneSequence* Sequence = Sequencer->GetFocusedMovieSceneSequence();
	UMovieScene* MovieScene = Sequence ? Sequence->GetMovieScene() : nullptr;
	if (NewCameraID.IsValid() && MovieScene)
	{
		if (ULevelSequenceEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<ULevelSequenceEditorSubsystem>())
		{
			Subsystem->AddDefaultTracksForActor(Sequencer, *NewCamera, NewCameraID);
		}

		// Because our spawn register never actually spawns, AddDefaultTracksForActor ends up creating a
		// duplicate top-level camera binding (with the CameraComponent and its property tracks under it)
		// instead of attaching them to our spawnable. Reparent its children onto NewCameraID and remove it.
		constexpr bool bCreateHandleIfMissing = false;
		const FGuid DuplicateCameraID = Sequencer->GetHandleToObject(NewCamera, bCreateHandleIfMissing);
		if (DuplicateCameraID.IsValid())
		{
			for (int32 PossessableIndex = 0; PossessableIndex < MovieScene->GetPossessableCount(); ++PossessableIndex)
			{
				FMovieScenePossessable& Possessable = MovieScene->GetPossessable(PossessableIndex);
				if (Possessable.GetParent() == DuplicateCameraID)
				{
					Possessable.SetParent(NewCameraID, MovieScene);
				}
			}

			MovieScene->RemovePossessable(DuplicateCameraID);
		}

		Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemAdded);
	}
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

#undef LOCTEXT_NAMESPACE
