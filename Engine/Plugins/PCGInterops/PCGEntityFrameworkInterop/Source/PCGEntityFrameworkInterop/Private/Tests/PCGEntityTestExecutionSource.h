// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGComponent.h"
#include "PCGGraphExecutionStateInterface.h"
#include "Templates/UniquePtr.h"
#include "UObject/Object.h"

#include "PCGEntityTestExecutionSource.generated.h"

/** Forwards to the state of a PCG component, except that it reports whether the generated output should replicate as the test sets it. Its resources are outered to the test source, so the component's outer check is not forwarded. */
class FPCGEntityTestExecutionState : public IPCGGraphExecutionState
{
public:
	FPCGEntityTestExecutionState(IPCGGraphExecutionState& InComponentState, bool bInShouldGeneratedOutputBeReplicated)
		: ComponentState(InComponentState)
		, bShouldGeneratedOutputBeReplicated(bInShouldGeneratedOutputBeReplicated)
	{
	}
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Whether generated output replicates is a placeholder until its design is settled.")
	virtual bool ShouldGeneratedOutputBeReplicated() const override { return bShouldGeneratedOutputBeReplicated; }

	virtual UPCGData* GetSelfData() const override { return ComponentState.GetSelfData(); }
	virtual int32 GetSeed() const override { return ComponentState.GetSeed(); }
	virtual FString GetDebugName() const override { return ComponentState.GetDebugName(); }
	virtual UWorld* GetWorld() const override { return ComponentState.GetWorld(); }
	virtual UObject* GetTarget() const override { return ComponentState.GetTarget(); }
	virtual bool IsActive() const override { return ComponentState.IsActive(); }
	virtual bool HasAuthority() const override { return ComponentState.HasAuthority(); }
	virtual FTransform GetTransform() const override { return ComponentState.GetTransform(); }
	virtual FBox GetBounds() const override { return ComponentState.GetBounds(); }
	virtual UPCGGraph* GetGraph() const override { return ComponentState.GetGraph(); }
	virtual UPCGGraphInstance* GetGraphInstance() const override { return ComponentState.GetGraphInstance(); }
	virtual void Cancel() override { ComponentState.Cancel(); }
	virtual void OnGraphExecutionAborted(bool bQuiet, bool bCleanupUnusedResources) override { ComponentState.OnGraphExecutionAborted(bQuiet, bCleanupUnusedResources); }
	virtual bool IsGenerating() const override { return ComponentState.IsGenerating(); }
	virtual FPCGManagedResourceContainer* GetManagedResourceContainer() override { return ComponentState.GetManagedResourceContainer(); }
	virtual FTransactionallySafeCriticalSection* GetManagedResourceContainerLock() override { return ComponentState.GetManagedResourceContainerLock(); }
	virtual IPCGBaseSubsystem* GetSubsystem() const override { return ComponentState.GetSubsystem(); }
	virtual IPCGGraphExecutionSource* GetOriginalSource() const override { return ComponentState.GetOriginalSource(); }

#if WITH_EDITOR
	virtual const PCGUtils::FExtraCapture& GetExtraCapture() const override { return ComponentState.GetExtraCapture(); }
	virtual PCGUtils::FExtraCapture& GetExtraCapture() override { return ComponentState.GetExtraCapture(); }
	virtual const FPCGGraphExecutionInspection& GetInspection() const override { return ComponentState.GetInspection(); }
	virtual FPCGGraphExecutionInspection& GetInspection() override { return ComponentState.GetInspection(); }
	virtual void RegisterDynamicTracking(const UPCGSettings* InSettings, const TArrayView<TPair<FPCGSelectionKey, bool>>& InDynamicKeysAndCulling) override { ComponentState.RegisterDynamicTracking(InSettings, InDynamicKeysAndCulling); }
	virtual void RegisterDynamicTracking(const FPCGSelectionKeyToSettingsMap& InKeysToSettings) override { ComponentState.RegisterDynamicTracking(InKeysToSettings); }
	virtual bool IsRefreshInProgress() const override { return ComponentState.IsRefreshInProgress(); }
#endif // WITH_EDITOR

private:
	IPCGGraphExecutionState& ComponentState;
	bool bShouldGeneratedOutputBeReplicated = true;
};

/** Test execution source: a PCG component's generation, with an execution state that says whether its output should replicate. */
UCLASS(MinimalAPI, NotBlueprintable, NotBlueprintType, Transient, HideDropdown, meta = (Hidden))
class UPCGEntityTestExecutionSource : public UObject, public IPCGGraphExecutionSource
{
	GENERATED_BODY()

public:
	void Initialize(UPCGComponent& InComponent, bool bInShouldGeneratedOutputBeReplicated)
	{
		Component = &InComponent;
		State = MakeUnique<FPCGEntityTestExecutionState>(InComponent.GetExecutionState(), bInShouldGeneratedOutputBeReplicated);
	}

	virtual IPCGGraphExecutionState& GetExecutionState() override { check(State); return *State; }
	virtual const IPCGGraphExecutionState& GetExecutionState() const override { check(State); return *State; }
	virtual UWorld* GetWorld() const override { return Component ? Component->GetWorld() : nullptr; }

private:
	UPROPERTY()
	TObjectPtr<UPCGComponent> Component;

	TUniquePtr<FPCGEntityTestExecutionState> State;
};
