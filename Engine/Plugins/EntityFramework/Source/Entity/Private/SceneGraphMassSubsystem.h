// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "EntityMassTransformQueue.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/SharedPointer.h"
#include "UpdateConnector.h"

#include "SceneGraphMassSubsystem.generated.h"

struct FMassArchetypeHandle;
struct FMassEntityManager;

/**
 * World-scoped home for SceneGraph -> Mass integration state that must live and die with its world.
 * Owns the transform publication queue and the node Initialize registers in the world's PrePhysics execution phase
 * (the UWorldExecutionSubsystem dependency initializes the phases first; without one the world gets no node and marks drop).
 * Also drives the Mass end-of-frame pass from the exit of the EndFrame window, after the transform computation its Setup stage publishes.
 * The window continues from the delegate UMassEndOfFrameSubsystem listens to by default, where two listeners have no order.
 * Deinitialization order between world subsystems is not guaranteed and not needed:
 * Release() unregisters at the execution manager, which stays valid after the phase itself was destroyed.
 * The publication logic lives in EntityMassHelper.cpp.
 * Lives in every world that hosts the Mass core (UMassSubsystemBase::DoesCoreSupportWorldType).
 * In editor builds that includes the editor preview worlds, which create the core for their first content (UMassSubsystemBase::RequestCoreForWorld).
 *
 * Also warns once per game world when SceneGraph entities have built Mass entities but mass.SimulationTickingEnabled is off:
 * Mass is not ticking such a world, so the presentation of those entities that goes through Mass stays empty with no other symptom.
 * The cvar is sampled once, when those entities exist and the world has begun play.
 * Turning it off later is not reported.
 */
UCLASS(MinimalAPI)
class USceneGraphMassSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void BeginDestroy() override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

	FSceneGraphMassTransformQueue& GetTransformQueue()
	{
		return TransformQueue;
	}

protected:
	/** Flags the first archetype carrying FVerseEntityFragment, which only SceneGraph entities contribute. */
	void OnNewMassArchetype(const FMassArchetypeHandle& ArchetypeHandle);

	/**
	 * Logs the disabled-ticking warning when both conditions are in (SceneGraph entities exist in Mass, the world has begun play).
	 * Waiting for begin play keeps a Game Feature Plugin that enables the cvar while activating before begin play from tripping it.
	 */
	void ReportDisabledSimulationTickingOnce();
	void ReleaseEndOfFramePassNode();

	FSceneGraphMassTransformQueue TransformQueue;
	/** The Mass end-of-frame pass, in the Post sub phase of the EndFrame window. */
	FUpdateConnector EndOfFramePassNode;

	TWeakPtr<FMassEntityManager> ObservedEntityManager;
	FDelegateHandle OnNewArchetypeHandle;

	bool bSceneGraphEntitiesInMass = false;
	bool bReportedDisabledSimulationTicking = false;
};
