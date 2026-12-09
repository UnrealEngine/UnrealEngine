// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGComponentBase.h"
#include "PCGComponentBaseExecutionState.h"
#include "PCGSettings.h"
#include "Elements/PCGActorSelector.h"
#include "Subsystems/IPCGBaseSubsystem.h"
#include "Tests/PCGComponentTestCommon.h"

#include "GameFramework/Actor.h"

#include "PCGComponentBaseTestLeaf.generated.h"

class UPCGComponentBaseTestLeaf;

/** Pass-through node that statically tracks one configurable key. */
UCLASS(MinimalAPI, NotBlueprintable, NotBlueprintType, Transient, HideDropdown, meta = (Hidden))
class UPCGComponentBaseTestTrackingSettings : public UPCGTrivialSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual void GetStaticTrackedKeys(FPCGSelectionKeyToSettingsMap& OutKeysToSettings, TArray<TObjectPtr<const UPCGGraph>>& OutVisitedGraphs) const override
	{
		OutKeysToSettings.FindOrAdd(TrackedKey).Emplace(this, bCullTracking);
	}
#endif // WITH_EDITOR

	FPCGSelectionKey TrackedKey;
	bool bCullTracking = true;
};

/** Subsystem double: a bare graph executor the tests tick themselves, recording how each execution ended. */
UCLASS(MinimalAPI, NotBlueprintable, NotBlueprintType, Transient, HideDropdown, meta = (Hidden))
class UPCGComponentBaseTestSubsystem : public UObject, public IPCGBaseSubsystem
{
	GENERATED_BODY()

public:
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	void Initialize() { InitializeBaseSubsystem(); }
	void Shutdown() { DeinitializeBaseSubsystem(); }
	using IPCGBaseSubsystem::Tick;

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
	using UPCGComponentBase::RestoreConstructionScriptEditorState;
	using UPCGComponentBase::UpdateTrackingCache;
#endif
#if WITH_EDITORONLY_DATA
	using UPCGComponentBase::ChangeTracker;
	using UPCGComponentBase::LoadedPreviewGeneratedGraphOutput;
#endif

	virtual void OnGraphChanged(UPCGGraphInterface* InGraph, EPCGChangeType ChangeType) override
	{
		++NumGraphChangedNotifications;
		Super::OnGraphChanged(InGraph, ChangeType);
	}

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

	/** Optional input element for tests that need to control when graph execution completes. */
	FPCGElementPtr InputElementOverride;

	/** Graph presence and change type of each non-trivial graph change that reached the runtime reaction. */
	TArray<TPair<bool, EPCGChangeType>> RuntimeGraphChanges;

#if WITH_EDITOR
	/** Bounds seen by RestoreStateAfterUndo, to verify the shared state is restored before the leaf reacts. */
	FBox BoundsAtRestoreStateAfterUndo = FBox(EForceInit::ForceInit);

	int32 NumRefreshes = 0;
	EPCGRefreshRequestResult RefreshRequestResult = EPCGRefreshRequestResult::Continue;

	/** Tracked on top of the graph's keys, as the legacy component does with its landscape input. */
	TOptional<FPCGSelectionKey> ExtraTrackedKey;

	/** Ignored regardless of the generation scopes, as the legacy component does with the landscape when its tracking is disabled. */
	const UObject* PolicyIgnoredChangeOrigin = nullptr;
#endif

protected:
	/** The fixture executes without a world subsystem or partition actors. */
	virtual FPCGTaskId ScheduleGenerationTasks(bool bForce, uint32 Grid, const TArray<FPCGTaskId>& InDependencies) override;
	virtual FPCGTaskId ScheduleCleanupTasks(bool bReleaseManagedResources, const TArray<FPCGTaskId>& InDependencies) override;

	virtual FPCGElementPtr CreateInputElement() const override
	{
		return InputElementOverride ? InputElementOverride : Super::CreateInputElement();
	}

	virtual void OnGraphChangedAtRuntime(bool bHasGraph, EPCGChangeType ChangeType) override { RuntimeGraphChanges.Emplace(bHasGraph, ChangeType); }
	virtual void OnGenerationStarted() override { ++NumGenerationStartedNotifications; }
#if WITH_EDITOR
	virtual void RestoreStateAfterUndo() override { BoundsAtRestoreStateAfterUndo = LastGeneratedBounds; }
	virtual void OnRefresh(bool bForceRefresh) override
	{
		++NumRefreshes;
		Super::OnRefresh(bForceRefresh);
	}
	virtual EPCGRefreshRequestResult ProcessRefreshRequest(EPCGChangeType ChangeType) override
	{
		return RefreshRequestResult;
	}
	virtual void AppendTrackedKeys(FPCGSelectionKeyToSettingsMap& InOutKeysToSettings) const override;
	virtual bool IsChangeOriginIgnoredByPolicy(const TArrayView<const UObject*> InChangeOrigins, const UObject*& OutFirstObjectFound, EPCGIgnoreChangeOriginReason& OutReason) const override;
#endif

private:
	FPCGComponentBaseTestLeafExecutionState ExecutionState;
};

/** The test leaf on a world-less actor, executable through the subsystem double once one is attached. */
struct FPCGComponentBaseTestLeafHarness
{
	FPCGComponentBaseTestLeafHarness()
		: Actor(NewObject<AActor>())
		, Leaf(NewObject<UPCGComponentBaseTestLeaf>(Actor))
	{
	}

	~FPCGComponentBaseTestLeafHarness()
	{
		if (Subsystem)
		{
			Subsystem->Shutdown();
		}
	}

	/** Gives the leaf its executor. The graph is the caller's. */
	void AttachExecutor()
	{
		Subsystem = NewObject<UPCGComponentBaseTestSubsystem>();
		Subsystem->Initialize();
		Leaf->ExecutionSubsystem = Subsystem;
	}

	FPCGTaskId Generate(bool bForce = false) const
	{
		return PCGComponentTestCommon::Generate(Leaf, bForce);
	}

	FPCGTaskId Cleanup(bool bImmediate = false) const
	{
		return PCGComponentTestCommon::Cleanup(Leaf, /*bReleaseManagedResources=*/true, bImmediate);
	}

	AActor* Actor = nullptr;
	UPCGComponentBaseTestLeaf* Leaf = nullptr;
	UPCGComponentBaseTestSubsystem* Subsystem = nullptr;
};
