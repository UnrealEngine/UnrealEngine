// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGGraphExecutionStateInterface.h"

class UPCGComponentBase;

/**
 * Execution-state adapter shared by the PCG actor components: the owner actor is the target and provides the bounds and the self data,
 * and the partition actors hosting the local components provide the grid relationships.
 */
class FPCGComponentBaseExecutionState : public IPCGGraphExecutionState
{
public:
	/** Reflection instantiates components through a helper constructor that leaves the adapter unbound; every other path binds it. */
	FPCGComponentBaseExecutionState() = default;
	PCG_API explicit FPCGComponentBaseExecutionState(UPCGComponentBase* InComponent);

	//~Begin IPCGGraphExecutionState interface
	PCG_API virtual UPCGData* GetSelfData() const override;
	PCG_API virtual int32 GetSeed() const override;
	PCG_API virtual FString GetDebugName() const override;
	PCG_API virtual FTransform GetTransform() const override;
	PCG_API virtual FTransform GetOriginalTransform() const override;
	PCG_API virtual UWorld* GetWorld() const override;
	PCG_API virtual UObject* GetTarget() const override;
	PCG_API virtual bool HasAuthority() const override;
	PCG_API virtual FBox GetBounds() const override;
	PCG_API virtual FBox GetOriginalBounds() const override;
	PCG_API virtual FBox GetLocalSpaceBounds() const override;
	PCG_API virtual FBox GetOriginalLocalSpaceBounds() const override;
	PCG_API virtual FBox GetTotalBounds() const override;
	PCG_API virtual UPCGGraph* GetGraph() const override;
	PCG_API virtual UPCGGraphInstance* GetGraphInstance() const override;
	PCG_API virtual void Cancel() override;
	PCG_API virtual void OnGraphExecutionAborted(bool bQuiet, bool bCleanupUnusedResources) override;
	PCG_API virtual bool IsGenerating() const override;
	PCG_API virtual bool IsGenerated() const override;
	PCG_API virtual FBox GetGeneratedBounds() const override;
	PCG_API virtual FPCGTaskId GetGenerationTaskId() const override;
	PCG_API virtual FPCGTaskId Generate(const FGenerateParams& InGenerateParams) override;
	PCG_API virtual FPCGTaskId Cleanup(const FCleanupParams& InCleanupParams) override;
	PCG_API virtual void ExecutePreGraph(FPCGContext* InContext) override;
	PCG_API virtual IPCGGraphExecutionSource* GetOriginalSource() const override;
	PCG_API virtual IPCGGraphExecutionSource* GetLocalSource(const FPCGGridDescriptor& GridDescriptor, const FIntVector& CellCoords) const override;
	PCG_API virtual bool IsPartitioned() const override;
	PCG_API virtual bool IsLocalSource() const override;
	PCG_API virtual bool Use2DGrid() const override;
	PCG_API virtual FPCGGridDescriptor GetGridDescriptor(uint32 InGridSize) const override;
	PCG_API virtual uint32 GetGenerationGridSize() const override;
	PCG_API virtual FIntVector GetGenerationGridCoords() const override;
	PCG_API virtual void StoreOutputDataForPin(const FString& InResourceKey, const FPCGDataCollection& InData) const override;
	PCG_API virtual const FPCGDataCollection* RetrieveOutputDataForPin(const FString& InResourceKey) const override;
	PCG_API virtual bool IsInPreviewMode() const override;
	PCG_API virtual FPCGManagedResourceContainer* GetManagedResourceContainer() override;
	PCG_API virtual FTransactionallySafeCriticalSection* GetManagedResourceContainerLock() override;
	PCG_API virtual void OnManagedResourceAdded(UPCGManagedResource* InResource) override;
	PCG_API virtual FPCGSourceDataContainer* GetSourceDataContainer() override;
	PCG_API virtual const FPCGSourceDataContainer* GetSourceDataContainer() const override;

	/** Actor components execute through the subsystem of their world only. */
	PCG_API virtual IPCGBaseSubsystem* GetSubsystem() const override;

#if PCG_PROFILING_ENABLED
	PCG_API virtual const PCGUtils::FExtraCapture& GetExtraCapture() const override;
	PCG_API virtual PCGUtils::FExtraCapture& GetExtraCapture() override;
	PCG_API virtual const FPCGGraphExecutionInspection& GetInspection() const override;
	PCG_API virtual FPCGGraphExecutionInspection& GetInspection() override;
#endif // PCG_PROFILING_ENABLED

#if WITH_EDITOR
	PCG_API virtual void RegisterDynamicTracking(const UPCGSettings* InSettings, const TArrayView<TPair<FPCGSelectionKey, bool>>& InDynamicKeysAndCulling) override;
	PCG_API virtual void RegisterDynamicTracking(const FPCGSelectionKeyToSettingsMap& InKeysToSettings) override;
	PCG_API virtual TArray<FPCGSelectionKey> GatherTrackingKeys() const override;
	PCG_API virtual bool IsKeyTrackedAndCulled(const FPCGSelectionKey& Key, bool& bOutIsCulled) const override;
	PCG_API virtual void ForEachSettingTrackingKey(const FPCGSelectionKey& InKey, const TFunctionRef<void(const FPCGSelectionKey&, const FPCGSettingsAndCulling&)> InCallback) const override;
	PCG_API virtual void AddLocalSourceDynamicTrackingKeys(const FPCGSelectionKeyToSettingsMap& LocalSourceDynamicTrackingKeys) override;
	PCG_API virtual void AddLocalSourceCurrentTrackingKeys(const FPCGSelectionKeyToSettingsMap& LocalSourceCurrentExecutionTrackingKeys, const TSet<const UPCGSettings*>& LocalSourceCurrentExecutionTrackingSettings) override;
	PCG_API virtual bool IsRefreshInProgress() const override;
	PCG_API virtual FPCGDynamicTrackingPriority GetDynamicTrackingPriority() const override;
	PCG_API virtual bool WasGeneratedThisSession() const override;
#endif // WITH_EDITOR
	//~End IPCGGraphExecutionState interface

protected:
	UPCGComponentBase* Component = nullptr;
};
