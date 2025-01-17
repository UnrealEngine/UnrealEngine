// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/PCGDataBinding.h"

#include "ComputeFramework/ComputeDataInterface.h"
#include "ComputeFramework/ComputeDataProvider.h"

#include "PCGDataLabelResolverDataInterface.generated.h"

class FPCGDataLabelResolverDataInterfaceParameters;

/** Data interface for mapping from data label to data index. */
UCLASS(ClassGroup = (Procedural))
class PCG_API UPCGDataLabelResolverDataInterface : public UComputeDataInterface
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataInterface Interface
	TCHAR const* GetClassName() const override { return TEXT("PCGDataLabelResolver"); }
	bool CanSupportUnifiedDispatch() const override { return true; }
	void GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	void GetSupportedOutputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	void GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const override;
	void GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const override;
	UComputeDataProvider* CreateDataProvider(TObjectPtr<UObject> InBinding, uint64 InInputMask, uint64 InOutputMask) const override;
	//~ End UComputeDataInterface Interface

	/** Label of the pin being resolved. */
	UPROPERTY()
	FName PinLabel;

	/** Whether the pin is an input or output pin. */
	UPROPERTY()
	bool bIsInput = false;

	/** Kernel that owns the pin being resolved. */
	UPROPERTY()
	TObjectPtr<const UPCGComputeKernel> Kernel = nullptr;
};

UCLASS()
class UPCGDataLabelResolverDataProvider : public UComputeDataProvider
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataProvider Interface
	FComputeDataProviderRenderProxy* GetRenderProxy() override;
	//~ End UComputeDataProvider Interface

	/** Map from data ID to data index for accessing the input data collection. */
	TArray<int32> DataIdToDataIndexMap;
};

class FPCGDataLabelResolverDataProviderProxy : public FComputeDataProviderRenderProxy
{
public:
	FPCGDataLabelResolverDataProviderProxy(const TArray<int32>& InDataIdToDataIndexMap)
		: DataIdToDataIndexMap(InDataIdToDataIndexMap)
	{}

	//~ Begin FComputeDataProviderRenderProxy Interface
	bool IsValid(FValidationData const& InValidationData) const override;
	void GatherDispatchData(FDispatchData const& InDispatchData) override;
	void AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData) override;
	//~ End FComputeDataProviderRenderProxy Interface

protected:
	using FParameters = FPCGDataLabelResolverDataInterfaceParameters;

	TArray<int32> DataIdToDataIndexMap;
	FRDGBufferSRVRef DataIdToDataIndexBufferSRV = nullptr;
};
