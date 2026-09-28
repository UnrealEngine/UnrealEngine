// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGComponentBase.h"
#include "PCGComponentBaseExecutionState.h"
#include "Subsystems/IPCGBaseSubsystem.h"

#include "PCGComponentBaseTestLeaf.generated.h"

class UPCGComponentBaseTestLeaf;

/** Subsystem double: a bare graph executor the tests tick themselves, recording how each execution ended. */
UCLASS(MinimalAPI, NotBlueprintable, NotBlueprintType, Transient, HideDropdown, meta = (Hidden))
class UPCGComponentBaseTestSubsystem : public UObject, public IPCGBaseSubsystem
{
	GENERATED_BODY()

public:
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	void Initialize() { InitializeBaseSubsystem(); }
	void Shutdown() { DeinitializeBaseSubsystem(); }

	/** Ticks the executor until it has no task left. */
	PCG_API void TickUntilIdle();

	//~Begin IPCGBaseSubsystem interface
	virtual void OnPCGSourceGenerationDone(IPCGGraphExecutionSource* InExecutionSource, EPCGGenerationStatus InStatus) override;
	//~End IPCGBaseSubsystem interface

	TArray<EPCGGenerationStatus> GenerationStatuses;
};

/** Adapter of the test leaf: the shared behaviour plus the knobs the tests need to drive an execution without a world. */
class FPCGComponentBaseTestLeafExecutionState : public FPCGComponentBaseExecutionState
{
public:
	FPCGComponentBaseTestLeafExecutionState() = default;
	explicit FPCGComponentBaseTestLeafExecutionState(UPCGComponentBaseTestLeaf* InComponent);

	//~Begin IPCGGraphExecutionState interface
	virtual FBox GetBounds() const override;
	virtual bool IsInPreviewMode() const override;
	virtual IPCGBaseSubsystem* GetSubsystem() const override;
	//~End IPCGGraphExecutionState interface

private:
	UPCGComponentBaseTestLeaf* GetLeaf() const;
};

/**
 * Test-only second actor-component leaf. Proves the shared base is usable without the legacy component's implicit-input caches,
 * generation triggers and runtime scheduling state. It is not a Lite component.
 */
UCLASS(MinimalAPI, NotBlueprintable, NotBlueprintType, NotPlaceable, Transient, HideDropdown, meta = (Hidden))
class UPCGComponentBaseTestLeaf : public UPCGComponentBase
{
	GENERATED_BODY()

public:
	UPCGComponentBaseTestLeaf(const FObjectInitializer& InObjectInitializer);

	//~Begin IPCGGraphExecutionSource interface
	virtual IPCGGraphExecutionState& GetExecutionState() override { return ExecutionState; }
	virtual const IPCGGraphExecutionState& GetExecutionState() const override { return ExecutionState; }
	//~End IPCGGraphExecutionSource interface

	using UPCGComponentBase::ClearGraphGeneratedOutput;
	using UPCGComponentBase::CompleteReconstruction;
	using UPCGComponentBase::LastGeneratedBounds;
	using UPCGComponentBase::RetainGeneratedOutputData;
	using UPCGComponentBase::SetManagedResources;
#if WITH_EDITOR
	using UPCGComponentBase::bWasGeneratedThisSession;
#endif
#if WITH_EDITORONLY_DATA
	using UPCGComponentBase::LoadedPreviewGeneratedGraphOutput;
#endif

	FPCGDataCollection& GetMutableGeneratedGraphOutput() { return GeneratedGraphOutput; }

	/** Stands in for an editing mode; the base only reads it through the execution state. */
	bool bIsInPreviewMode = false;

	/** Bounds reported to the executor. Invalid bounds make a generation abort before anything is scheduled. */
	FBox Bounds = FBox(FVector(-100.0), FVector(100.0));

	/** Executes the leaf in place of the world subsystem it does not have. */
	UPROPERTY()
	TObjectPtr<UPCGComponentBaseTestSubsystem> ExecutionSubsystem;

	int32 NumGraphChangedNotifications = 0;
	int32 NumGenerationStartedNotifications = 0;

#if WITH_EDITOR
	/** Bounds seen by RefreshAfterUndo, to verify the shared state is restored before the leaf reacts. */
	FBox BoundsAtRefreshAfterUndo = FBox(EForceInit::ForceInit);
#endif

protected:
	virtual void OnGraphChanged(UPCGGraphInterface* InGraph, EPCGChangeType ChangeType) override { ++NumGraphChangedNotifications; }
	virtual void OnGenerationStarted() override { ++NumGenerationStartedNotifications; }
#if WITH_EDITOR
	virtual void RefreshAfterUndo() override { BoundsAtRefreshAfterUndo = LastGeneratedBounds; }
#endif

private:
	FPCGComponentBaseTestLeafExecutionState ExecutionState;
};
