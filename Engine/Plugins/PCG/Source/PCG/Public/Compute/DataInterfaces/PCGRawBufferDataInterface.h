// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compute/DataInterfaces/PCGComputeDataInterface.h"

#include "RenderGraphResources.h"
#include "RHIResources.h"

#include "PCGRawBufferDataInterface.generated.h"

struct FPCGDataCollectionDesc;
class FPCGRawBufferDataInterfaceParameters;
class UPCGRawBufferData;

/** A data interface for a simple array of uint values. No data format header or attributes, just raw array access. */
UCLASS(ClassGroup = (Procedural))
class UPCGRawBufferDataInterface : public UPCGExportableDataInterface
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataInterface Interface
	TCHAR const* GetClassName() const override { return TEXT("PCGRawBuffer"); }
	PCG_API void GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	PCG_API void GetSupportedOutputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	PCG_API void GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const override;
	PCG_API TCHAR const* GetShaderVirtualPath() const override;
	PCG_API void GetShaderHash(FString& InOutKey) const override;
	PCG_API void GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const override;
	PCG_API UComputeDataProvider* CreateDataProvider() const override;
	//~ End UComputeDataInterface Interface

	bool GetRequiresZeroInitialization() const { return bRequiresZeroInitialization; }
	void SetRequiresZeroInitialization(bool bInZeroInit) { bRequiresZeroInitialization = bInZeroInit; }

protected:
	/** Whether to perform full 0-initialization of the buffer. */
	UPROPERTY()
	bool bRequiresZeroInitialization = false;
};

UCLASS()
class UPCGRawBufferDataProvider : public UPCGExportableDataProvider
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataProvider Interface
	PCG_API virtual void Initialize(const UComputeDataInterface* InDataInterface, UObject* InBinding, uint64 InInputMask, uint64 InOutputMask) override;
	PCG_API virtual bool PrepareForExecute_GameThread(UPCGDataBinding* InBinding) override;
	PCG_API virtual FComputeDataProviderRenderProxy* GetRenderProxy() override;
	PCG_API virtual void Reset() override;
	//~ End UComputeDataProvider Interface

protected:
	int32 SizeBytes = INDEX_NONE;

	bool bZeroInitialize = false;

	UPROPERTY()
	TObjectPtr<const UPCGRawBufferData> DataToUpload;

	/** Set instead of DataToUpload when the input is a GPU-resident raw buffer proxy; re-registered rather than uploaded. */
	TRefCountPtr<FRDGPooledBuffer> ExternalBufferForReuse;
};

class FPCGRawBufferDataProviderProxy : public FComputeDataProviderRenderProxy
{
public:
	struct FParams
	{
		int32 SizeBytes = 0;
		bool bZeroInitialize = false;
		const UPCGRawBufferData* DataToUpload = nullptr;
		TRefCountPtr<FRDGPooledBuffer> ExternalBufferForReuse;
		TSharedPtr<const FPCGDataCollectionDesc> PinDesc;
		EPCGExportMode ExportMode = EPCGExportMode::NoExport;
		FName OutputPinLabel;
		FName OutputPinLabelAlias;
		TWeakObjectPtr<UPCGRawBufferDataProvider> DataProviderWeakPtr;
	};

	PCG_API FPCGRawBufferDataProviderProxy(const FParams& InParams);

	//~ Begin FComputeDataProviderRenderProxy Interface
	PCG_API bool IsValid(FValidationData const& InValidationData) const override;
	PCG_API void AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData) override;
	PCG_API void GatherDispatchData(FDispatchData const& InDispatchData) override;
	//~ End FComputeDataProviderRenderProxy Interface

protected:
	using FParameters = FPCGRawBufferDataInterfaceParameters;

	int32 SizeBytes = INDEX_NONE;

	bool bZeroInitialize = false;

	EPCGExportMode ExportMode = EPCGExportMode::NoExport;

	FName OutputPinLabel;
	FName OutputPinLabelAlias;

	TSharedPtr<const FPCGDataCollectionDesc> PinDesc;

	/** Generation count of the data provider when the proxy was created. */
	uint64 OriginatingGenerationCount = 0;

	FRDGBufferRef Data = nullptr;
	FRDGBufferSRVRef DataSRV = nullptr;
	FRDGBufferUAVRef DataUAV = nullptr;

	TArray<uint32> DataToUpload;

	TRefCountPtr<FRDGPooledBuffer> ExternalBufferForReuse;

	TWeakObjectPtr<UPCGRawBufferDataProvider> DataProviderWeakPtr;
};
