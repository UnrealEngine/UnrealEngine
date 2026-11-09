// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/Processor.h"

#include "SceneGraphTransformPublicationProcessor.generated.h"

/**
 * Publishes the SceneGraph transforms queued since the last publication (UE::SceneGraphAPI::Mass::FlushDirtyTransforms) from the Setup stage of the Mass end-of-frame pass.
 * The PrePhysics publication node serves the simulation consumers inside the world tick.
 * This one serves presentation: a pose written after PrePhysics, by physics or a direct edit, reaches the render state in the frame that draws it.
 * Mass is processing while this runs, so the flush publishes through a deferred command that the Setup stage's end flush lands before the Apply stage consumes it.
 */
UCLASS()
class USceneGraphTransformPublicationProcessor final : public UMassProcessor
{
	GENERATED_BODY()

public:
	USceneGraphTransformPublicationProcessor();

	/** Work while the world's transform queue holds publications. */
	virtual bool HasPendingWork(const FMassEntityManager& EntityManager) override;

protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;
};
