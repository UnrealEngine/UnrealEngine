// Copyright Epic Games, Inc. All Rights Reserved.

#include "TakeRecorderWorldSource.h"

#include "AssetRegistry/AssetData.h"
#include "TakeRecorderSources.h"
#include "TakeRecorderActorSource.h"
#include "TakeRecorderSourcesUtils.h"
#include "TakesUtils.h"

#include "LevelSequence.h"
#include "GameFramework/WorldSettings.h"

#include "ISequencer.h"
#include "MovieSceneFolder.h"
#include "ITakeRecorderSourcesManager.h"

#include "ILevelSequenceEditorToolkit.h"
#include "Subsystems/AssetEditorSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TakeRecorderWorldSource)

UTakeRecorderWorldSourceSettings::UTakeRecorderWorldSourceSettings(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
	, bRecordWorldSettings(true)
	, bAutotrackActors(true)
	, bAllowEditorOnlyActors(false)
	, bOnlyRecordMoveableActors(true)
{
}

void UTakeRecorderWorldSourceSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		SaveConfig();
	}
}

UTakeRecorderWorldSource::UTakeRecorderWorldSource(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{
	TrackTint = FColor(129, 129, 129);
}

TArray<UTakeRecorderSource*> UTakeRecorderWorldSource::PreRecording(ULevelSequence* InSequence, FMovieSceneSequenceID InSequenceID, ULevelSequence* InRootSequence, FManifestSerializer* InManifestSerializer)
{
	TArray<UTakeRecorderSource*> NewSources;

	UTakeRecorderSources* Sources = ITakeRecorderSourcesManager::GetChecked().FindOrAddSources(InSequence);

	// Get the first PIE world's world settings
	UWorld* World = TakeRecorderSourcesUtils::GetSourceWorld(InSequence);

	if (!World)
	{
		return NewSources;
	}

	if (bRecordWorldSettings)
	{
		AWorldSettings* WorldSettings = World ? World->GetWorldSettings() : nullptr;

		if (!WorldSettings)
		{
			return NewSources;
		}

		for (auto Source : Sources->GetSources())
		{
			if (Source->IsA<UTakeRecorderActorSource>())
			{
				UTakeRecorderActorSource* ActorSource = Cast<UTakeRecorderActorSource>(Source);
				if (ActorSource->Target.IsValid())
				{
					if (ActorSource->Target.Get() == WorldSettings)
					{
						return NewSources;
					}
				}
			}
		}

		UTakeRecorderActorSource* ActorSource = NewObject<UTakeRecorderActorSource>(Sources, UTakeRecorderActorSource::StaticClass(), NAME_None, RF_Transactional);
		ActorSource->Target = WorldSettings;

		// Send a PropertyChangedEvent so the class catches the callback and rebuilds the property map. We can't rely on the Actor rebuilding the map on PreRecording
		// because that would wipe out any user adjustments from one added natively.
		FPropertyChangedEvent PropertyChangedEvent(UTakeRecorderActorSource::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UTakeRecorderActorSource, Target)), EPropertyChangeType::ValueSet);
		ActorSource->PostEditChangeProperty(PropertyChangedEvent);

		NewSources.Add(ActorSource);
		WorldSource = ActorSource;
	}

	if (bAutotrackActors)
	{
		AutotrackActors(InSequence, World);
		for (const TWeakObjectPtr<UTakeRecorderActorSource>& Source : AutotrackedSources)
		{
			if (Source.IsValid())
			{
				NewSources.Add(Source.Get());
			}
		}		
	}

	return NewSources;
}

TArray<UTakeRecorderSource*> UTakeRecorderWorldSource::PostRecording(class ULevelSequence* InSequence, class ULevelSequence* InRootSequence, const bool bCancelled)
{
	TArray<UTakeRecorderSource*> SourcesToRemove;

	if (WorldSource.IsValid())
	{
		SourcesToRemove.Add(WorldSource.Get());
	}

	for (const TWeakObjectPtr<UTakeRecorderActorSource>& Source : AutotrackedSources)
	{
		if (Source.IsValid())
		{
			SourcesToRemove.Add(Source.Get());
		}
	}

	return SourcesToRemove;
}

FText UTakeRecorderWorldSource::GetDisplayTextImpl() const
{
	return NSLOCTEXT("UTakeRecorderWorldSource", "Label", "World");
}

FText UTakeRecorderWorldSource::GetAddSourceDisplayTextImpl() const
{
    return NSLOCTEXT("UTakeRecorderWorldSource", "TakeRecorderDisplayName", "World Recorder");
}

bool UTakeRecorderWorldSource::CanAddSource(UTakeRecorderSources* InSources) const
{
	for (UTakeRecorderSource* Source : InSources->GetSources())
	{
		if (Source->IsA<UTakeRecorderWorldSource>())
		{
			return false;
		}
	}
	return true;
}

void UTakeRecorderWorldSource::AutotrackActors(class ULevelSequence* InSequence, UWorld* InWorld)
{
	if (!InWorld || !GEditor)
	{
		return;
	}

	IAssetEditorInstance*        AssetEditor = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->FindEditorForAsset(InSequence, false);
	ILevelSequenceEditorToolkit* LevelSequenceEditor = static_cast<ILevelSequenceEditorToolkit*>(AssetEditor);

	TSharedPtr<ISequencer> SequencerPtr = LevelSequenceEditor ? LevelSequenceEditor->GetSequencer() : nullptr;

	if (!SequencerPtr.IsValid())
	{
		return;
	}

	UTakeRecorderSources* Sources = ITakeRecorderSourcesManager::GetChecked().FindOrAddSources(InSequence);

	TArray<AActor*> ActorsBeingRecorded;
	if (WorldSource.IsValid() && WorldSource.Get()->Target.IsValid())
	{
		ActorsBeingRecorded.Add(WorldSource.Get()->Target.Get());
	}

	if (Sources)
	{
		for (UTakeRecorderSource* Source : Sources->GetSources())
		{
			if (Source->IsA<UTakeRecorderActorSource>())
			{
				UTakeRecorderActorSource* ActorSource = Cast<UTakeRecorderActorSource>(Source);
				if (ActorSource && ActorSource->Target.IsValid())
				{
					ActorsBeingRecorded.Add(ActorSource->Target.Get());
				}
			}
		}
	}

	AutotrackedSources.Reset();
	for (ULevel* Level : InWorld->GetLevels())
	{
		if (Level)
		{
			for (AActor* Actor : Level->Actors)
			{
				if (Actor && !ActorsBeingRecorded.Contains(Actor))
				{
					if (CanRecordActor(Actor))
					{
						UTakeRecorderActorSource* ActorSource = NewObject<UTakeRecorderActorSource>(Sources, UTakeRecorderActorSource::StaticClass(), NAME_None, RF_Transactional);
						ActorSource->Target = Actor;

						// Force the update to the recorded property map after change the actor source target. 
						FPropertyChangedEvent PropertyChangedEvent(UTakeRecorderActorSource::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UTakeRecorderActorSource, Target)), EPropertyChangeType::ValueSet);
						ActorSource->PostEditChangeProperty(PropertyChangedEvent);

						// Add the source to our tracking table.
						AutotrackedSources.Add(ActorSource);
					}
				}				
			}
		}
	}
}

bool UTakeRecorderWorldSource::CanRecordActor(AActor* Actor) const
{
	if (!::IsValid(Actor))
	{
		return false;
	}

	// Skip editor-only actors
	if (!bAllowEditorOnlyActors && Actor->IsEditorOnly())
	{
		return false;
	}

	// Skip actors with no root component or root component not movable
	if (bOnlyRecordMoveableActors)
	{
		if (!Actor->GetRootComponent() || Actor->GetRootComponent()->Mobility == EComponentMobility::Static)
		{
			return false;
		}
	}

	return true;
}
