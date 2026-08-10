// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraphMassSubsystem.h"

#include "Engine/World.h"
#include "EntityMassHelper.h"
#include "ExecutionEngine.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SceneGraphMassSubsystem)

void USceneGraphMassSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// UWorldExecutionSubsystem initializes first so its phase can host the node; a missing phase (ensure'd) leaves this world without publication.
	UWorldExecutionSubsystem* ExecutionSubsystem = Collection.InitializeDependency<UWorldExecutionSubsystem>();
	FExecutionPhase* PrePhysicsPhase = ExecutionSubsystem != nullptr ? ExecutionSubsystem->GetPrePhysics() : nullptr;
	if (ensureMsgf(PrePhysicsPhase != nullptr, TEXT("%hs: no PrePhysics execution phase - SceneGraph transforms will not publish into Mass in this world"), __FUNCTION__))
	{
		TransformQueue.PublicationNode = PrePhysicsPhase->RegisterFunction(
			[WeakWorld = TWeakObjectPtr<UWorld>(GetWorld())](float /*DeltaTime*/)
			{
				if (UWorld* World = WeakWorld.Get())
				{
					UE::SceneGraphAPI::Mass::FlushDirtyTransforms(World);
				}
			});
	}
}

void USceneGraphMassSubsystem::Deinitialize()
{
	TransformQueue.Release();

	Super::Deinitialize();
}
