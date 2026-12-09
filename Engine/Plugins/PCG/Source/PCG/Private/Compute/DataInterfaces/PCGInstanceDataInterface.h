// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compute/DataInterfaces/PCGComputeDataInterface.h"

#include "RHIResources.h"

#include "PCGInstanceDataInterface.generated.h"

class FPCGInstanceDataInterfaceParameters;
class FPrimitiveSceneProxy;
class IPCGRuntimePrimitiveFactory;
class UPCGSettings;
class UComputeKernel;
struct FPCGContextHandle;

/** Data Interface for writing instance data (transform and custom floats) to an intermediate buffer, which is then injected into the GPU Scene. */
UCLASS(ClassGroup = (Procedural))
class UPCGInstanceDataInterface : public UPCGComputeDataInterface
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataInterface Interface
	TCHAR const* GetClassName() const override { return TEXT("PCGInstanceData"); }
	void GetSupportedOutputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	void GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const override;
	TCHAR const* GetShaderVirtualPath() const override;
	void GetShaderHash(FString& InOutKey) const override;
	void GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const override;
	void GetDefines(FComputeKernelDefinitionSet& OutDefinitionSet) const override;
	bool GetRequiresPostSubmitCall() const override { return true; }
	UComputeDataProvider* CreateDataProvider() const override;
	//~ End UComputeDataInterface Interface

	void SetInputPinProvidingData(FName InInputPinProvidingData) { InputPinProvidingData = InInputPinProvidingData; }

	int32 GetCullingCellExtent() const { return CullingCellExtent; }
	void SetCullingCellExtent(int32 InGridSize) { CullingCellExtent = InGridSize; }

	bool GetWritesSkinningData() const { return bWritesSkinningData; }
	void SetWritesSkinningData(bool bInWritesSkinningData) { bWritesSkinningData = bInWritesSkinningData; }

protected:
	UPROPERTY()
	FName InputPinProvidingData = NAME_None;

	/** Extent of culling cells in cm. */
	UPROPERTY()
	int32 CullingCellExtent = 0;

	/** True when the producing spawner can drive a per-instance animation index. */
	UPROPERTY()
	bool bWritesSkinningData = false;

private:
	static TCHAR const* TemplateFilePath;
};

/** Compute Framework Data Provider for writing to the GPU Scene. */
UCLASS()
class UPCGInstanceDataProvider : public UPCGComputeDataProvider
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataProvider Interface
	virtual void Initialize(const UComputeDataInterface* InDataInterface, UObject* InBinding, uint64 InInputMask, uint64 InOutputMask) override;
	virtual bool PrepareForExecute_GameThread(UPCGDataBinding* InBinding) override;
	virtual bool PostExecute(UPCGDataBinding* InBinding) override;
	FComputeDataProviderRenderProxy* GetRenderProxy() override;
	virtual void Reset() override;
	//~ End UComputeDataProvider Interface

	TSharedPtr<IPCGRuntimePrimitiveFactory> PrimitiveFactory;

	uint32 NumInstancesAllPrimitives = 0;

	uint32 NumCustomFloatsPerInstance = 0;

	/** Whether instance data has been applied to scene and operation is complete. */
	bool bWroteInstances = false;

	/** Number of culling cells per primitive when using the dense cell grid. */
	int32 NumCullingCellsTotal = 1;

	/** Slot count of the sparse culling cell hash table, 0 when using the dense cell grid. */
	int32 CellHashTableSize = 0;

	/** Hashed cells only: per-slot (instance count, cumulative instance offset), built by the spawner data provider. */
	TArray<FUintVector2> SlotInstanceParams;

	/** Whether to allocate per-instance skinning values. */
	bool bWritesSkinningData = false;

	TWeakPtr<FPCGContextHandle> ContextHandle;
};

class FPCGInstanceDataProviderProxy : public FComputeDataProviderRenderProxy
{
public:
	struct FParams
	{
		TSharedPtr<IPCGRuntimePrimitiveFactory> PrimitiveFactory;
		uint32 NumInstancesAllPrimitives = 0;
		uint32 NumCustomFloatsPerInstance = 0;
		int32 NumCullingCellsTotal = 1;
		int32 CellHashTableSize = 0;
		TArray<FUintVector2> SlotInstanceParams;
		bool bWritesSkinningData = false;
		uint32 Seed = 42;
		TWeakObjectPtr<UPCGInstanceDataProvider> DataProvider;
		TWeakPtr<FPCGContextHandle> ContextHandle;
	};

	FPCGInstanceDataProviderProxy(const FParams& InParams);

	//~ Begin FComputeDataProviderRenderProxy Interface
	bool IsValid(FValidationData const& InValidationData) const override;
	void AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData) override;
	void GatherDispatchData(FDispatchData const& InDispatchData) override;
	void PostSubmit(FComputeContext& Context) const override;
	//~ End FComputeDataProviderRenderProxy Interface

protected:
	using FParameters = FPCGInstanceDataInterfaceParameters;

	bool bIsValid = false;

	TSharedPtr<IPCGRuntimePrimitiveFactory> PrimitiveFactory;

	/** Instance transforms of all instances across all primitives. Three float4s per instance. */
	FRDGBufferRef InstanceData = nullptr;
	FRDGBufferUAVRef InstanceDataUAV = nullptr;

	/** Custom float data for all instances across all primitives. N per instance. Number of custom floats N comes from inputs (and is static). */
	FRDGBufferRef InstanceCustomFloatData = nullptr;
	FRDGBufferUAVRef InstanceCustomFloatDataUAV = nullptr;

	/** NumInstanceSlots per-slot instance counters followed by NumPrimitives per-primitive written totals. Updated atomically; must match PCGInstanceDataInterface.ush. */
	FRDGBufferRef WriteCounters = nullptr;
	FRDGBufferUAVRef WriteCountersUAV = nullptr;

	/** One animation transform slot per instance across all primitives, or a single dummy element when nothing animates. */
	FRDGBufferRef InstanceSkinningData = nullptr;
	FRDGBufferUAVRef InstanceSkinningDataUAV = nullptr;

	FRDGBufferSRVRef PrimitiveParametersSRV = nullptr;

	uint32 NumInstancesAllPrimitives = 0;
	uint32 NumCustomFloatsPerInstance = 0;
	int32 NumCullingCellsTotal = 1;
	int32 CellHashTableSize = 0;
	TArray<FUintVector2> SlotInstanceParams;
	bool bWritesSkinningData = false;

	/** Total instance slots (dense: primitives x cells, hashed: hash table size). Computed in AllocateResources. */
	uint32 NumInstanceSlots = 1;

	uint32 Seed = 42;

	TWeakObjectPtr<UPCGInstanceDataProvider> DataProvider;
	uint64 DataProviderGeneration = 0;

	TWeakPtr<FPCGContextHandle> ContextHandle;
};
