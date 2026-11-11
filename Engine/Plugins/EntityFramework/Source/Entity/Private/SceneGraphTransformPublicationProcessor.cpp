// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraphTransformPublicationProcessor.h"

#include "Engine/World.h"
#include "EntityMassHelper.h"
#include "Mass/ExecutionContext.h"
#include "MassEndOfFrameSubsystem.h"
#include "MassEngineTypes.h"
#include "SceneGraphMassSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SceneGraphTransformPublicationProcessor)

USceneGraphTransformPublicationProcessor::USceneGraphTransformPublicationProcessor()
{
	// The queue and the dirty flags it releases are game-thread state.
	bRequiresGameThreadExecution = true;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	SetProcessingPhaseName(UE::MassEngine::EndOfFrameStageNames::Setup);
	ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::SetupRenderState);
	// The world's queue drives this processor, not an entity query, so it stays registered without one and HasPendingWork answers for the queue.
	QueryBasedPruning = EMassQueryBasedPruning::Never;
}

void USceneGraphTransformPublicationProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	if (UWorld* World = ExecutionContext.GetWorld())
	{
		UE::SceneGraphAPI::Mass::FlushDirtyTransforms(World);
	}
}

bool USceneGraphTransformPublicationProcessor::HasPendingWork(const FMassEntityManager& EntityManager)
{
	USceneGraphMassSubsystem* Subsystem = UWorld::GetSubsystem<USceneGraphMassSubsystem>(EntityManager.GetWorld());
	return Subsystem != nullptr && Subsystem->GetTransformQueue().Entries.IsEmpty() == false;
}
