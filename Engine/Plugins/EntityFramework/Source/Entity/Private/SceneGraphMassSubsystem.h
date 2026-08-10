// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntityMassTransformQueue.h"
#include "Subsystems/WorldSubsystem.h"

#include "SceneGraphMassSubsystem.generated.h"

/**
 * World-scoped home for SceneGraph -> Mass integration state that must live and die with its world.
 * Owns the transform publication queue and the node Initialize registers in the world's PrePhysics execution phase
 * (the UWorldExecutionSubsystem dependency initializes the phases first; without one the world gets no node and marks drop).
 * Deinitialization order between world subsystems is not guaranteed and not needed:
 * Release() unregisters at the execution manager, which stays valid after the phase itself was destroyed.
 * The publication logic lives in EntityMassHelper.cpp.
 */
UCLASS(MinimalAPI)
class USceneGraphMassSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	FSceneGraphMassTransformQueue& GetTransformQueue()
	{
		return TransformQueue;
	}

protected:
	FSceneGraphMassTransformQueue TransformQueue;
};
