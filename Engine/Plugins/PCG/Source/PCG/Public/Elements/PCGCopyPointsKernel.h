// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/PCGComputeKernel.h"

#include "Compute/PCGPinPropertiesGPU.h"

#include "PCGCopyPointsKernel.generated.h"

class UPCGCopyPointsSettings;

UCLASS()
class UPCGCopyPointsKernel : public UPCGComputeKernel
{
	GENERATED_BODY()

public:
	void Initialize(const UPCGCopyPointsSettings* InSettings, bool bLogDescriptions);

	virtual const UPCGSettings* GetSettings() const override;
	virtual bool IsKernelValid(FPCGContext* InContext = nullptr, bool bQuiet = true) const override;
	virtual bool ComputeOutputBindingDataDesc(const UPCGComputeGraph* InGraph, FName InOutputPinLabel, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const override;
	virtual int ComputeThreadCount(const UPCGDataBinding* Binding) const override;
#if WITH_EDITOR
	virtual FString GetCookedSource(const UPCGComputeGraph* InComputeGraph) const override;
	virtual FString GetEntryPoint() const override { return TEXT("PCGCopyPointsCS"); }
	void CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const override;
#endif
	virtual void GetInputPins(TArray<FPCGPinProperties>& OutPins) const override;
	virtual void GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const override;

public:
	UPROPERTY()
	TObjectPtr<const UPCGCopyPointsSettings> Settings;
};
