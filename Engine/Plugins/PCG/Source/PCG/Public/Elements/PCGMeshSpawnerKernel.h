// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compute/PCGComputeKernel.h"

#include "PCGMeshSpawnerKernel.generated.h"

class UPCGMeshSpawnerSettingsBase;

namespace PCGMeshSpawnerKernelConstants
{
	const FName InstanceCountsPinLabel = TEXT("InstanceCounts");
	const FName PrimitiveTablePinLabel = TEXT("PrimitiveTable");
	const FName CullingCellMinMaxPositionsPinLabel = TEXT("CullingCellMinMaxPositions");
	const FName CellHashTablePinLabel = TEXT("CellHashTable");
}

/** Spawn pass shared by the static and skinned mesh spawner nodes. */
UCLASS()
class UPCGMeshSpawnerKernel : public UPCGComputeKernel
{
	GENERATED_BODY()

public:
	virtual TSharedPtr<const FPCGDataCollectionDesc> ComputeOutputBindingDataDesc(FName InOutputPinLabel, UPCGDataBinding* InBinding) const override;
	virtual int ComputeThreadCount(const UPCGDataBinding* Binding) const override;
#if WITH_EDITOR
	virtual const TCHAR* GetSourceFilePath() const override { return TEXT("/Plugin/PCG/Private/Elements/PCGMeshSpawner.usf"); }
	virtual FString GetCookedSource(FPCGGPUCompilationContext& InOutContext) const override;
	virtual FString GetEntryPoint() const override { return TEXT("PCGMeshSpawnerCS"); }
	virtual void CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const override;
	virtual void CreateAdditionalOutputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const override;
	virtual bool UploadInputPinDataToGPU(FName InPinLabel) const override;
#endif
	virtual void AddStaticCreatedStrings(TArray<FString>& InOutStringTable) const override;
	virtual void GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const override;

	virtual void GetInputPins(TArray<FPCGPinProperties>& OutPins) const override;
	virtual void GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const override;

	void SetUseRawInstanceCountsBuffer(bool bInUseRawInstanceCountsBuffer) { bUseRawInstanceCountsBuffer = bInUseRawInstanceCountsBuffer; }

	bool GetProduceOutputPoints() const { return bProduceOutputPoints; }
	void SetProduceOutputPoints(bool bInProduceOutputPoints) { bProduceOutputPoints = bInProduceOutputPoints; }

	int32 GetTargetCullingGridSize() const { return TargetCullingGridSize; }
	void SetTargetCullingGridSize(int32 InTargetCullingGridSize) { TargetCullingGridSize = InTargetCullingGridSize; }

	bool GetHasCellHashTable() const { return bHasCellHashTable; }
	void SetHasCellHashTable(bool bInHasCellHashTable) { bHasCellHashTable = bInHasCellHashTable; }

protected:
#if WITH_EDITOR
	virtual bool PerformStaticValidation() override;
#endif

protected:
	/** Consume the instance counts as a raw buffer instead of an attribute set. */
	UPROPERTY()
	bool bUseRawInstanceCountsBuffer = false;

	UPROPERTY()
	bool bProduceOutputPoints = true;

	/** Optionally divide primitive instances into cells and pass to renderer to aid culling. */
	UPROPERTY()
	int32 TargetCullingGridSize = 0;

	/** True when an analysis kernel feeds the CellHashTable pin (by-attribute / primitive-data selection). Weighted selection has no analysis pass, so the pin and its shader references are compiled out. */
	UPROPERTY()
	bool bHasCellHashTable = false;
};
