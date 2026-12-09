// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityQuery.h"
#include "Mass/Processor.h"

#include "SceneGraphTransformPublicationProcessor.generated.h"

/**
 * Publishes the SceneGraph transforms queued since the last publication (UE::SceneGraphAPI::Mass::FlushDirtyTransforms) from the Setup stage of the Mass end-of-frame pass.
 * The PrePhysics publication node serves the simulation consumers inside the world tick.
 * This one serves presentation: a pose written after PrePhysics, by physics or a direct edit, reaches the render state in the frame that draws it.
 * Mass is processing while this runs, so the flush publishes through a deferred command that the Setup stage's end flush lands before the Apply stage consumes it.
 * Ahead of the transforms it publishes the render offsets (UE::SceneGraphAPI::Mass::FlushRenderOffsets), once per Mass end-of-frame pass.
 * Evaluating an offset can reevaluate a transform, so the pose an offset was measured from is published in the same pass.
 * Its query lists the entities that carry a render offset: each is asked again every pass and its fragment is rewritten in place.
 */
UCLASS()
class USceneGraphTransformPublicationProcessor final : public UMassProcessor
{
	GENERATED_BODY()

public:
	USceneGraphTransformPublicationProcessor();

	/** Work while the world's transform queue holds publications or render offset evaluations, or while a render offset is carried or counted. */
	virtual bool HasPendingWork(const FMassEntityManager& EntityManager) override;

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	/** The SceneGraph entities that carry FMassRenderOffsetFragment. */
	FMassEntityQuery CarriedRenderOffsetQuery;
};
