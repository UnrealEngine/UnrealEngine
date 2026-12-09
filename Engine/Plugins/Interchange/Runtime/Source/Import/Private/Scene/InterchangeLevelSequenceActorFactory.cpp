// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scene/InterchangeLevelSequenceActorFactory.h"

#include "InterchangeLevelSequenceActorFactoryNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeFactoryBaseNode.h"

#include "Engine/World.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeLevelSequenceActorFactory)

UClass* UInterchangeLevelSequenceActorFactory::GetFactoryClass() const
{
	return ALevelSequenceActor::StaticClass();
}

UObject* UInterchangeLevelSequenceActorFactory::ProcessActor(AActor& SpawnedActor, const UInterchangeActorFactoryNode& FactoryNode, const UInterchangeBaseNodeContainer& NodeContainer, const FImportSceneObjectsParams& /*Params*/)
{
	ALevelSequenceActor* SequenceActor = Cast<ALevelSequenceActor>(&SpawnedActor);
	const UInterchangeLevelSequenceActorFactoryNode* SequenceActorNode = Cast<UInterchangeLevelSequenceActorFactoryNode>(&FactoryNode);
	if (!SequenceActor || !SequenceActorNode)
	{
		return SpawnedActor.GetRootComponent();
	}

	FString LevelSequenceFactoryNodeUid;
	if (SequenceActorNode->GetCustomLevelSequenceFactoryNodeUid(LevelSequenceFactoryNodeUid) && !LevelSequenceFactoryNodeUid.IsEmpty())
	{
		if (const UInterchangeFactoryBaseNode* SequenceFactoryNode = NodeContainer.GetFactoryNode(LevelSequenceFactoryNodeUid))
		{
			FSoftObjectPath ReferenceObject;
			if (SequenceFactoryNode->GetCustomReferenceObject(ReferenceObject))
			{
				if (ULevelSequence* LevelSequence = Cast<ULevelSequence>(ReferenceObject.TryLoad()))
				{
					// Set the asset directly (not SetSequence()) to avoid edit-time player re-init; the player picks it
					// up with PlaybackSettings when the actor initializes in a game world.
					SequenceActor->LevelSequenceAsset = LevelSequence;
				}
			}
		}
	}

	bool bAutoPlay = false;
	SequenceActorNode->GetCustomAutoPlay(bAutoPlay);
	SequenceActor->PlaybackSettings.bAutoPlay = bAutoPlay;
	// Written in both states, so an actor reused by a reimport ends up like a newly spawned one: looping indefinitely
	// when auto-playing, otherwise the engine default of playing once.
	SequenceActor->PlaybackSettings.LoopCount.Value = bAutoPlay ? -1 : 0;

	// In a world that has already begun play, SpawnActor ran PostInitializeComponents and BeginPlay before the values
	// above were set, so the player never received them. Hand them over now. An editor world needs nothing: PIE builds
	// its copy of the actor from these properties.
	if (const UWorld* World = SequenceActor->GetWorld(); World && World->HasBegunPlay())
	{
		if (ULevelSequencePlayer* Player = SequenceActor->GetSequencePlayer())
		{
			Player->SetPlaybackSettings(SequenceActor->PlaybackSettings);
			SequenceActor->InitializePlayer();
			if (bAutoPlay && !Player->IsPlaying())
			{
				Player->Play();
			}
		}
	}

	return SpawnedActor.GetRootComponent();
}
