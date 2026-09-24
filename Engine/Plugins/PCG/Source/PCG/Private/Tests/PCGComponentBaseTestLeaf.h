// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGComponentBase.h"

#include "PCGComponentBaseTestLeaf.generated.h"

class UPCGComponentBaseTestLeaf;

/** Minimal execution-state adapter for the test leaf. Every query is answered from the shared base storage. */
class FPCGComponentBaseTestLeafExecutionState : public IPCGGraphExecutionState
{
	friend class UPCGComponentBaseTestLeaf;

public:
	//~Begin IPCGGraphExecutionState interface
	virtual UPCGData* GetSelfData() const override { return nullptr; }
	virtual int32 GetSeed() const override;
	virtual FString GetDebugName() const override;
	virtual UWorld* GetWorld() const override;
	virtual UObject* GetTarget() const override;
	virtual bool HasAuthority() const override { return true; }
	virtual FTransform GetTransform() const override;
	virtual FBox GetBounds() const override { return FBox(EForceInit::ForceInit); }
	virtual UPCGGraph* GetGraph() const override;
	virtual UPCGGraphInstance* GetGraphInstance() const override;
	virtual void Cancel() override {}
	virtual void OnGraphExecutionAborted(bool bQuiet, bool bCleanupUnusedResources) override {}
	virtual bool IsGenerating() const override;
	virtual bool IsGenerated() const override;
	virtual FBox GetGeneratedBounds() const override;
	virtual FPCGTaskId GetGenerationTaskId() const override;
	virtual bool IsInPreviewMode() const override;
	virtual IPCGGraphExecutionSource* GetOriginalSource() const override;
	virtual FPCGManagedResourceContainer* GetManagedResourceContainer() override;
	virtual FTransactionallySafeCriticalSection* GetManagedResourceContainerLock() override;
	virtual void OnManagedResourceAdded(UPCGManagedResource* InResource) override;
	virtual FPCGSourceDataContainer* GetSourceDataContainer() override;
	virtual const FPCGSourceDataContainer* GetSourceDataContainer() const override;

#if PCG_PROFILING_ENABLED
	virtual const PCGUtils::FExtraCapture& GetExtraCapture() const override;
	virtual PCGUtils::FExtraCapture& GetExtraCapture() override;
	virtual const FPCGGraphExecutionInspection& GetInspection() const override;
	virtual FPCGGraphExecutionInspection& GetInspection() override;
#endif // PCG_PROFILING_ENABLED

#if WITH_EDITOR
	virtual void RegisterDynamicTracking(const UPCGSettings* InSettings, const TArrayView<TPair<FPCGSelectionKey, bool>>& InDynamicKeysAndCulling) override {}
	virtual void RegisterDynamicTracking(const FPCGSelectionKeyToSettingsMap& InKeysToSettings) override {}
	virtual bool IsRefreshInProgress() const override { return false; }
	virtual bool WasGeneratedThisSession() const override;
#endif // WITH_EDITOR
	//~End IPCGGraphExecutionState interface

private:
	UPCGComponentBaseTestLeaf* Component = nullptr;
};

/**
 * Test-only second actor-component leaf. Proves the shared base is usable without the legacy component's implicit-input caches,
 * generation triggers and runtime scheduling state. It is neither a Lite component nor a generation pipeline.
 */
UCLASS(MinimalAPI, NotBlueprintable, NotBlueprintType, NotPlaceable, Transient, HideDropdown, meta = (Hidden))
class UPCGComponentBaseTestLeaf : public UPCGComponentBase
{
	GENERATED_BODY()

	friend class FPCGComponentBaseTestLeafExecutionState;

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

	int32 NumGraphChangedNotifications = 0;

#if WITH_EDITOR
	/** Bounds seen by RefreshAfterUndo, to verify the shared state is restored before the leaf reacts. */
	FBox BoundsAtRefreshAfterUndo = FBox(EForceInit::ForceInit);
#endif

protected:
	virtual void OnGraphChanged(UPCGGraphInterface* InGraph, EPCGChangeType ChangeType) override { ++NumGraphChangedNotifications; }
#if WITH_EDITOR
	virtual void RefreshAfterUndo() override { BoundsAtRefreshAfterUndo = LastGeneratedBounds; }
#endif

private:
	FPCGComponentBaseTestLeafExecutionState ExecutionState;
};
