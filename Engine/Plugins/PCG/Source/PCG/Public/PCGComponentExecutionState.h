// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGComponentBaseExecutionState.h"

class UPCGComponent;

/** Legacy component specialization: implicit inputs, component-owned partitioning, runtime generation and editor tracking. */
class FPCGComponentExecutionState : public FPCGComponentBaseExecutionState
{
public:
	FPCGComponentExecutionState() = default;
	explicit FPCGComponentExecutionState(UPCGComponent* InComponent);

	virtual UPCGData* GetSelfData() const override;
	virtual FTransform GetOriginalTransform() const override;
	virtual bool IsActive() const override;
	virtual FBox GetOriginalBounds() const override;
	virtual FBox GetLocalSpaceBounds() const override;
	virtual FBox GetOriginalLocalSpaceBounds() const override;
	virtual FBox GetTotalBounds() const override;
	virtual bool Use2DGrid() const override;
	virtual bool IsManagedByRuntimeGenSystem() const override;
	virtual const UPCGSchedulingPolicyBase* GetRuntimeGenSchedulingPolicy() const override;
	virtual const FPCGRuntimeGenerationRadii& GetGenerationRadii() const override;
	virtual double GetGenerationRadiusFromGrid(uint32 InGrid) const override;
	virtual double GetCleanupRadiusFromGrid(uint32 InGrid) const override;
	virtual IPCGGraphExecutionSource* GetOriginalSource() const override;
	virtual IPCGGraphExecutionSource* GetLocalSource(const FPCGGridDescriptor& GridDescriptor, const FIntVector& CellCoords) const override;
	virtual bool IsPartitioned() const override;
	virtual bool IsLocalSource() const override;
	virtual FPCGGridDescriptor GetGridDescriptor(uint32 InGridSize) const override;
	virtual uint32 GetGenerationGridSize() const override;
	virtual FIntVector GetGenerationGridCoords() const override;
	virtual bool IsInPreviewMode() const override;
	virtual void StoreOutputDataForPin(const FString& InResourceKey, const FPCGDataCollection& InData) const override;
	virtual const FPCGDataCollection* RetrieveOutputDataForPin(const FString& InResourceKey) const override;

	UE_DEPRECATED_OVERRIDE(5.8, "Call/Implement Generate instead.")
	virtual FPCGTaskId GenerateLocalGetTaskId(EPCGHiGenGrid Grid = EPCGHiGenGrid::Uninitialized) override;

#if WITH_EDITOR
	virtual void RegisterDynamicTracking(const UPCGSettings* InSettings, const TArrayView<TPair<FPCGSelectionKey, bool>>& InDynamicKeysAndCulling) override;
	virtual void RegisterDynamicTracking(const FPCGSelectionKeyToSettingsMap& InKeysToSettings) override;
	virtual TArray<FPCGSelectionKey> GatherTrackingKeys() const override;
	virtual bool IsKeyTrackedAndCulled(const FPCGSelectionKey& Key, bool& bOutIsCulled) const override;
	virtual void ForEachSettingTrackingKey(const FPCGSelectionKey& InKey, const TFunctionRef<void(const FPCGSelectionKey&, const FPCGSettingsAndCulling&)> InCallback) const override;
	virtual void AddLocalSourceDynamicTrackingKeys(const FPCGSelectionKeyToSettingsMap& LocalSourceDynamicTrackingKeys) override;
	virtual void AddLocalSourceCurrentTrackingKeys(const FPCGSelectionKeyToSettingsMap& LocalSourceCurrentExecutionTrackingKeys, const TSet<const UPCGSettings*>& LocalSourceCurrentExecutionTrackingSettings) override;

	virtual bool IsRefreshInProgress() const override;
	virtual FPCGDynamicTrackingPriority GetDynamicTrackingPriority() const override;
#endif // WITH_EDITOR

private:
	UPCGComponent* GetComponent() const;
};
