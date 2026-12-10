// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "PCGCommon.h"

#include "Containers/Array.h"
#include "Math/Vector.h"
#include "Templates/Function.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectPtr.h"

class AActor;
class FAutomationTestBase;
class UPCGComponent;
class UPCGGraph;
class UPCGSubsystem;
class UWorld;

namespace PCGTestsCommon
{

/** Changes a component's grid offset; optionally sends the editor property notification to refresh registered sources. */
void SetComponentGridCellOffset(UPCGComponent* Component, const FVector& Offset, bool bNotifyChange = false);

struct FRuntimeGenTestWorldConfig
{
	FVector BoundsCenter = FVector::ZeroVector;
	FVector BoundsExtent = FVector(100.0);
	EPCGHiGenGrid GridSize = EPCGHiGenGrid::Grid4;
	bool bUse2DGrid = true;
	bool bCreateEditorWorld = false;
	bool bCreateWorldPartition = false;
};

/** Isolated, scene-free world for CPU runtime generation tests. Build Graph, then call Start(). */
class FRuntimeGenTestWorld : public FGCObject
{
public:
	explicit FRuntimeGenTestWorld(const FRuntimeGenTestWorldConfig& Config = {});
	virtual ~FRuntimeGenTestWorld() override;

	FRuntimeGenTestWorld(const FRuntimeGenTestWorld&) = delete;
	FRuntimeGenTestWorld& operator=(const FRuntimeGenTestWorld&) = delete;

	//~ Begin FGCObject interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	//~ End FGCObject interface

	/** Registers a partitioned runtime component after graph configuration is complete. */
	void Start();

	/** Adds or moves the sole generation source. No player controller or editor viewport is needed. */
	void SetGenerationSourceLocation(const FVector& Location);

	/** Pumps core callbacks and the world's PCG subsystem. Gameplay, engine-frame waits and rendering are not simulated. */
	void Tick();

	/** Reports a failure with partition/task counts if the predicate does not succeed within thirty seconds. */
	bool TickUntil(FAutomationTestBase& Test, const TCHAR* Description, TFunctionRef<bool()> Predicate);

	/** Returns only local components mapped to this fixture's original component, excluding unused pooled actors. */
	TArray<UPCGComponent*> GetLocalComponents() const;

	TObjectPtr<UWorld> World;
	TObjectPtr<UPCGGraph> Graph;
	TObjectPtr<UPCGComponent> Component;

private:
	TObjectPtr<UPCGSubsystem> Subsystem;
	TObjectPtr<AActor> GenerationSourceActor;
};

}

#endif // WITH_EDITOR
