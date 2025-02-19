// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/PCGComputeKernel.h"

#include "PCGMetadataPartitionKernel.generated.h"

class UPCGMetadataPartitionSettings;

UCLASS()
class UPCGMetadataPartitionKernel : public UPCGComputeKernel
{
	GENERATED_BODY()

public:
	void Initialize(const UPCGMetadataPartitionSettings* InSettings, bool bLogDescriptions);

	virtual const UPCGSettings* GetSettings() const override;
	virtual bool IsKernelValid(FPCGContext* InContext = nullptr, bool bQuiet = true) const override;
	virtual bool ComputeOutputBindingDataDesc(const UPCGComputeGraph* InGraph, FName InOutputPinLabel, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const override;
	virtual int ComputeThreadCount(const UPCGDataBinding* Binding) const override;
#if WITH_EDITOR
	virtual FString GetCookedSource(const UPCGComputeGraph* InComputeGraph) const override;
	virtual FString GetEntryPoint() const override { return TEXT("PCGMetadataPartitionCS"); }
	void CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const override;
	// Split graph to update element counts on CPU before proceeding. Compacts data for downstream kernels.
	virtual bool SplitGraphAtOutput() const override { return true; }
#endif
	virtual void GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const override;
	virtual bool DoesOutputPinRequireElementCounters(FName InOutputPinLabel) const override { return true; }
	virtual void GetInputPins(TArray<FPCGPinProperties>& OutPins) const override;
	virtual void GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const override;

public:
	UPROPERTY()
	TObjectPtr<const UPCGMetadataPartitionSettings> Settings;
};
