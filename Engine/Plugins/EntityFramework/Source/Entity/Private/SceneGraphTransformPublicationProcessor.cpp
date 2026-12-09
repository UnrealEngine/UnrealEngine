// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneGraphTransformPublicationProcessor.h"

#include "Engine/World.h"
#include "EntityCommonFragments.h"
#include "EntityMassHelper.h"
#include "EntityMassTransformQueue.h"
#include "Mass/ExecutionContext.h"
#include "MassEndOfFrameSubsystem.h"
#include "MassEngineRenderPoseFragments.h"
#include "MassEngineTypes.h"
#include "SceneGraphMassSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SceneGraphTransformPublicationProcessor)

USceneGraphTransformPublicationProcessor::USceneGraphTransformPublicationProcessor()
	: CarriedRenderOffsetQuery(*this)
{
	// The queue and the dirty flags it releases are game-thread state.
	bRequiresGameThreadExecution = true;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	SetProcessingPhaseName(UE::MassEngine::EndOfFrameStageNames::Setup);
	ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::SetupRenderState);
	// The world's queue drives this processor as much as its query does.
	// So it stays registered while nothing matches, and HasPendingWork answers for both.
	QueryBasedPruning = EMassQueryBasedPruning::Never;
}

void USceneGraphTransformPublicationProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	CarriedRenderOffsetQuery.AddRequirement<FVerseEntityFragment>(EMassFragmentAccess::ReadOnly);
	CarriedRenderOffsetQuery.AddRequirement<FMassRenderOffsetFragment>(EMassFragmentAccess::ReadWrite);
}

void USceneGraphTransformPublicationProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	if (UWorld* World = ExecutionContext.GetWorld())
	{
		// The offsets first: evaluating one can reevaluate a transform, and the transform flush then publishes that pose in the same pass.
		UE::SceneGraphAPI::Mass::FlushRenderOffsets(EntityManager, ExecutionContext, CarriedRenderOffsetQuery);
		UE::SceneGraphAPI::Mass::FlushDirtyTransforms(World);
	}
}

bool USceneGraphTransformPublicationProcessor::HasPendingWork(const FMassEntityManager& EntityManager)
{
	USceneGraphMassSubsystem* Subsystem = UWorld::GetSubsystem<USceneGraphMassSubsystem>(EntityManager.GetWorld());
	if (Subsystem == nullptr)
	{
		return false;
	}
	const FSceneGraphMassTransformQueue& Queue = Subsystem->GetTransformQueue();
	// The count can outlive the entities it counted, and only a flush corrects it.
	return !Queue.Entries.IsEmpty() || Queue.HasRenderOffsetWork() || Super::HasPendingWork(EntityManager);
}
