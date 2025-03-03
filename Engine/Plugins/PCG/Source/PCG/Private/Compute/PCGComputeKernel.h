// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ComputeFramework/ComputeKernel.h"

#include "ComputeFramework/ComputeGraph.h"
#include "UObject/ObjectKey.h"

#include "PCGComputeKernel.generated.h"

class UPCGComputeGraph;
class UPCGDataBinding;
class UPCGSettings;
struct FPCGContext;
struct FPCGDataCollectionDesc;
struct FPCGGPUCompilationContext;
struct FPCGKernelAttributeKey;
struct FPCGPinProperties;
struct FPCGPinPropertiesGPU;

UCLASS(Abstract)
class UPCGComputeKernel : public UComputeKernel
{
	GENERATED_BODY()

public:
	void Initialize(bool bLogDescriptions);

	/** Get/set index of kernel in kernels array on owning compute graph. */
	int32 GetKernelIndex() const { return KernelIndex; }
	void SetKernelIndex(int32 InKernelIndex) { KernelIndex = InKernelIndex; }

	/** Gets settings for node associated with this kernel, if any. */
	virtual const UPCGSettings* GetSettings() const { return nullptr; }

	/** Performs validation and returns true if this node is suitable for deployment to the GPU. */
	virtual bool IsKernelValid(FPCGContext* InContext = nullptr, bool bQuiet = true) const { return true; }

#if WITH_EDITOR
	/** Produces the node specific portion of kernel shader source text, including the main entry point. */
	virtual FString GetCookedSource(const UPCGComputeGraph* InComputeGraph) const PURE_VIRTUAL(UPCGComputeKernel::GetCookedSource, return {};);

	/** Get the name of the main kernel function in the source. This name is also displayed in GPU profile scopes. */
	virtual FString GetEntryPoint() const PURE_VIRTUAL(UPCGComputeKernel::GetEntryPoint, return TEXT("Main"););

	/** Create additional input data interfaces to marshal any required input data. */
	virtual void CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const {}

	/** Create additional output data interfaces to marshal any required output data. */
	virtual void CreateAdditionalOutputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const {}

	/** Whether compute graphs should be split at the output of this node. Useful for reading back runtime statistics or diagnostic info before continuing. */
	virtual bool SplitGraphAtOutput() const { return false; }
#endif

	/** Compute a description of data that will be output from pin InOutputPinLabel. */
	virtual bool ComputeOutputBindingDataDesc(const UPCGComputeGraph* InGraph, FName InOutputPinLabel, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const PURE_VIRTUAL(UPCGComputeKernel::ComputeOutputBindingDataDesc, return {};);

	/** Compute how many threads should be dispatched to execute this node on the GPU. */
	virtual int ComputeThreadCount(const UPCGDataBinding* Binding) const PURE_VIRTUAL(UPCGComputeKernel::GetCookedSource, return 0;);

	/** Get any data labels that are used statically by this node. */
	virtual void GetDataLabels(FName InPinLabel, TArray<FString>& OutDataLabels) const {}

	/** Initialize all buffer data to 0. This is not free so should only be used when kernel execution requires 0-initialized data, such as for counters. */
	virtual bool DoesOutputPinRequireZeroInitialization(FName InOutputPinLabel) const { return false; }

	/** Whether the output pin should have a buffer of counters attached, useful for compaction and other counting requirements. */
	virtual bool DoesOutputPinRequireElementCounters(FName InOutputPinLabel) const { return false; }

	/** Add any strings emitted by this node that are known statically at compile time. */
	virtual void AddStaticCreatedStrings(TArray<FString>& InOutStringTable) const {}

	/** Get all the attributes read or written by this node for which we know the name and type statically. In cases that only the
	* attribute name used by the node is known (example: user specifies SM Spawner instance data attributes by name only, not type), the attribute
	* is omitted from this list and must be resolved at execution time in the data provider.
	*/
	virtual void GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const {}

	/** Get multiplier to be applied to the dispatched thread count. */
	virtual uint32 GetThreadCountMultiplier() const { return 1u; }

	/** Multiplier to be applied to the element count of each output data. */
	virtual uint32 GetElementCountMultiplier(FName InOutputPinLabel) const { return 1u; }

	/** Helper to compute data descriptions when data is entirely determined by pin properties. */
	void ComputeDataDescFromPinProperties(const FPCGPinPropertiesGPU& OutputPinProps, const TArrayView<const FPCGPinProperties>& InInputPinProps, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutPinDesc) const;

	/** Do any validation of the PCG node. Returns true if node is valid and GPU execution can proceed. */
	bool ValidatePCGNode(FPCGContext* InContext, bool bQuiet, const UPCGSettings* InSettings) const;

	virtual void GetInputPins(TArray<FPCGPinProperties>& OutPins) const {}
	virtual void GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const {}

	virtual bool GetLogDataDescriptions() const { return bLogDataDescriptions; }

protected:
	/** Index into kernels array on owning compute graph. */
	UPROPERTY()
	int32 KernelIndex = INDEX_NONE;

	UPROPERTY()
	bool bLogDataDescriptions = false;
};
