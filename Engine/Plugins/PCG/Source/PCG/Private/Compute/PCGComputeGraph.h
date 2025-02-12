// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/PCGDataForGPU.h"

#include "ComputeFramework/ComputeGraph.h"
#include "ComputeFramework/ComputeKernel.h"
#include "ComputeFramework/ComputeKernelCompileResult.h"

#include "UObject/ObjectKey.h"

#include "PCGComputeGraph.generated.h"

class UPCGComputeKernel;
class UPCGDataBinding;
class UPCGNode;
class UPCGPin;
class UPCGStaticMeshSpawnerKernel;

/** Helper struct for serializing data labels. */
USTRUCT()
struct FPCGDataLabels
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FString> Labels;
};

/** Helper struct for serializing map of pin name to data labels. */
USTRUCT()
struct FPCGPinDataLabels
{
	GENERATED_BODY()

	UPROPERTY()
	TMap</*PinLabel*/FName, FPCGDataLabels> PinToDataLabels;
};

/** An input or output pin of a kernel. Compute graph does not internally have 'pins' so this is useful for mapping between kernel data and PCG pins. */
USTRUCT()
struct FPCGKernelPin
{
	GENERATED_BODY()

public:
	FPCGKernelPin() = default;

	explicit FPCGKernelPin(int32 InKernelIndex, FName InPinLabel, bool bInIsInput)
		: KernelIndex(InKernelIndex)
		, PinLabel(InPinLabel)
		, bIsInput(bInIsInput)
	{
	}

	bool operator==(const FPCGKernelPin& Other) const = default;

public:
	UPROPERTY()
	int32 KernelIndex = INDEX_NONE;

	UPROPERTY()
	FName PinLabel = NAME_None;

	UPROPERTY()
	bool bIsInput = false;

	friend uint32 GetTypeHash(const FPCGKernelPin& In);
};

UCLASS()
class UPCGComputeGraph : public UComputeGraph
{
	GENERATED_BODY()

public:
	//~Begin UComputeGraph interface
	void OnKernelCompilationComplete(int32 InKernelIndex, FComputeKernelCompileResults const& InCompileResults) override;
	//~End UComputeGraph interface

	/** Get the attribute table collated statically during compilation. */
	const FPCGKernelAttributeTable& GetStaticAttributeTable() const { return StaticAttributeTable; }

	/** Get the data labels collated statically during compilation. */
	const TMap</*KernelIndex*/int32, FPCGPinDataLabels>& GetStaticDataLabelsTable() const { return StaticDataLabelsTable; }

	/** Get the strings collated statically during compilation. */
	const TArray<FString>& GetStaticStringTable() const { return StringTable; }

	// Get description of data produced or consumed by a pin on a kernel.
	bool ComputeKernelBindingDataDesc(int32 InKernelIndex, FName InPinLabel, bool bInIsInputPin, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const;

	// Get description of data produced or consumed by a binding in the graph. In compute graph a binding is a single function that is exposed to a kernel.
	// in PCG a pin is a data interface (multiple incident edges on an input pin will be merged using a DI).
	bool ComputeKernelBindingDataDesc(int32 InBindingIndex, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const;

	/** Bindings in compute graphs roughly map to a single API on a Data Interface, like GetNumData(). There can be multiple bindings per PCG edge. */
	int32 GetBindingIndex(int32 InKernelIndex, FName InPinLabel, bool bInIsInput) const;

	const FName* GetVirtualPinLabelFromBindingIndex(int32 InBindingIndex) const { return CPUDataBindingToVirtualPinLabel.Find(InBindingIndex); }

	bool IsGraphValid(FPCGContext* InContext = nullptr, bool bQuiet = true) const;

	void DebugLogDataDescriptions(const UPCGDataBinding* InBinding) const;

public:
	TMap<TObjectKey<const UPCGNode>, TArray<FComputeKernelCompileMessage>> KernelToCompileMessages;
	
	/** Node corresponding to each kernel, useful for compilation feedback. */
	UPROPERTY()
	TArray<TSoftObjectPtr<const UPCGNode>> KernelToNode;

	/** List of settings for all nodes that spawn static meshes, so we can do required primitive & DI setup when compute graph element executes. */
	UPROPERTY()
	TArray<TObjectPtr<const UPCGStaticMeshSpawnerKernel>> StaticMeshSpawners;

	UPROPERTY()
	bool bLogDataDescriptions = false;

protected:
	UPROPERTY()
	TMap</*BindingIndex*/int32, /*PinLabel*/FName> KernelBindingToPinLabel;

	UPROPERTY()
	TMap</*DownstreamBindingIndex*/int32, /*UpstreamBindingIndex*/int32> DownstreamToUpstreamBinding;

	/** Global attribute information collated during compilation. */
	UPROPERTY()
	FPCGKernelAttributeTable StaticAttributeTable;

	/** Global data label information collated during compilation. */
	UPROPERTY()
	TMap</*KernelIndex*/int32, FPCGPinDataLabels> StaticDataLabelsTable;

	/** String table collated during compilation. */
	UPROPERTY()
	TArray<FString> StringTable;

	UPROPERTY()
	TMap<FPCGKernelPin, /*FirstBindingIndex*/int32> KernelPinToFirstBinding;

	/** Binding index to virtual label for bindings that are that receive data from nodes executing on the CPU or in separate compute graphs. */
	UPROPERTY()
	TMap</*BindingIndex*/int32, /*VirtualPinLabel*/FName> CPUDataBindingToVirtualPinLabel;

	friend class FPCGGraphCompilerGPU;
};
