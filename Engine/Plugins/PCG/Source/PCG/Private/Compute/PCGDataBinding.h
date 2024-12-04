// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGData.h"
#include "Compute/PCGDataForGPU.h"

#include "PCGDataBinding.generated.h"

class UPCGComponent;
class UPCGComputeGraph;
class UPCGProxyForGPUData;

USTRUCT()
struct FPCGSpawnerPrimitives
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<TObjectPtr<UPrimitiveComponent>> Primitives;

	UPROPERTY()
	TArray<FBox> PrimitiveMeshBounds;

	/** Cumulative distribution function values (one per primitive) to enable choosing a primitive based on a random draw value. */
	UPROPERTY()
	TArray<float> SelectionCDF;

	// Same for all primitives
	UPROPERTY()
	uint32 NumCustomFloats = 0;

	// Same for all primitives
	UPROPERTY()
	TArray<FUintVector4> AttributeIdOffsetStrides;

	UPROPERTY()
	int32 SelectorAttributeId = INDEX_NONE;

	UPROPERTY()
	TArray<int32> PrimitiveStringKeys;

	UPROPERTY()
	uint32 NumInstancesAllPrimitives = 0;
};

struct FPCGDataToDebug
{
	TStrongObjectPtr<const UPCGProxyForGPUData> Proxy;
	TWeakObjectPtr<const UPCGSettings> ProducerSettings;
	FName PinLabel;
};

UCLASS(Transient, Category = PCG)
class UPCGDataBinding : public UObject
{
	GENERATED_BODY()

public:
	void Initialize(const UPCGComputeGraph* InComputeGraph, TWeakObjectPtr<UPCGComponent> InSourceComponent, const FPCGDataCollection& InComputeGraphElementInputData, const FPCGKernelAttributeTable& InAttributeStaticTable);

	int32 GetAttributeId(const FPCGKernelAttributeKey& InAttribute) const { return AttributeTable.GetAttributeId(InAttribute); }
	int32 GetAttributeId(FName InName, EPCGKernelAttributeType InType) const { return AttributeTable.GetAttributeId(InName, InType); }

	/** Get the set of all unique strings entering the compute graph. */
	const TArray<FString>& GetStringTable() const { return StringTable; }

	/** Get description of data produced by an output pin. */
	bool GetOutputPinDataDesc_GameThread(FName InProducerPinLabel, const UPCGSettings* InProducerSettings, FPCGDataCollectionDesc& OutDescription) const;
	bool GetOutputPinDataDesc_GameThread(const UPCGPin* InProducerPin, const UPCGSettings* InProducerSettings, FPCGDataCollectionDesc& OutDescription) const;

	/** If the output pin is a connected upstream pin of the compute graph (on a CPU node or a GPU node from a different compute graph), returns a description of this data. */
	bool ComputeCPUOutputPinDataDesc(const UPCGPin* OutputPin, FPCGDataCollectionDesc& OutDesc) const;

	void ReceiveDataFromGPU_GameThread(const UPCGProxyForGPUData* InData, const UPCGSettings* InProducerSettings, EPCGExportMode InExportMode, FName InPinLabel, FName InPinLabelAlias);

	void ReceiveElementCountsFromGPU_GameThread(FName InPinLabel, const TArray<uint32>& InCounters);

	void ApplyElementCounts_GameThread();

	using FSourceBufferAndAttributeIndex = TPair<TSharedPtr<const FPCGProxyForGPUDataCollection>, /*Source Metadata Attribute Index*/int32>;

	const TMap<FSourceBufferAndAttributeIndex, /*Attribute Index*/int32>& GetAttributeIdRemap() const { return AttributeIdRemap; }

private:
	void InitializeInputData(const FPCGDataCollection& InComputeGraphElementInputData);

	/** Loop over all metadata attributes in all input data ensure all attributes are registered in attribute table. */
	void AddInputDataAttributesToTable(const FPCGDataCollection& InComputeGraphElementInputData);

	void BuildStringTable();

	void DebugLogDataDescriptions();

public:
	UPROPERTY()
	TWeakObjectPtr<UPCGComponent> SourceComponent;

	/** Compute graph element output data. Data items are labelled with unique virtual output pin labels so that the can be routed correctly by the graph
	 * executor to downstream nodes. */
	UPROPERTY()
	FPCGDataCollection OutputDataCollection;

	UPROPERTY()
	TObjectPtr<const UPCGComputeGraph> Graph = nullptr;

	/** All the node input pins that have edges that cross from CPU to GPU. */
	UPROPERTY()
	TSet<TSoftObjectPtr<const UPCGPin>> InputPins;

	/** Input pin label aliases generated during compilation so that every GPU input pin receiving data from CPU has a unique label which can be used
	 * to retrieve the data for this pin from the compute graph element data collection. */
	UPROPERTY()
	TMap<TSoftObjectPtr<const UPCGPin>, FName> InputPinLabelAliases;

	/** Data arriving on compute graph element. Since the compute graph is collapsed to a single element, all data crossing from CPU to GPU is in a single collection. */
	UPROPERTY()
	FPCGDataCollection InputDataCollection;

	UPROPERTY()
	TMap<TObjectPtr<const UPCGSettings>, FPCGSpawnerPrimitives> MeshSpawnersToPrimitives;

	TArray<FPCGDataToDebug> DataToDebug;
	TArray<FPCGDataToDebug> DataToInspect;

	/** Final element counts read back from GPU. */
	TMap<FName, TArray<uint32>> PinToElementCounts;

protected:
	/** All attributes present in graph at execution time. Coherent across all graph branches. Seeded using statically known created attributes at compile time, then
	 * augmented with incoming attributes from input data collection at runtime. */
	UPROPERTY()
	FPCGKernelAttributeTable AttributeTable;

	UPROPERTY()
	TArray<FString> StringTable;

	/** Remaps attribute IDs to avoid collisions with this compute graph's attribute IDs. */
	TMap<FSourceBufferAndAttributeIndex, /*Attribute ID*/int32> AttributeIdRemap;

	/** Cache of data descriptions computed for output pins to amortized cost of building data descriptions. */
	mutable TMap<const UPCGPin*, FPCGDataCollectionDesc> OutputPinDataDescriptionCache;
};
