// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/BuiltInKernels/PCGMeshSpawnerAnalysisKernel.h"

#include "Compute/PCGDataBinding.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Compute/Data/PCGRawBufferData.h"
#include "Compute/DataInterfaces/PCGHashTableDataInterface.h"
#include "Compute/DataInterfaces/BuiltInKernels/PCGMeshSpawnerAnalysisDataInterface.h"
#include "Graph/PCGGPUGraphCompilationContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSpawnerAnalysisKernel)

// GetNumCounterSlots caps slot counts against the largest stride; these are the strides it must cover.
static_assert(PCGSMSpawnerAnalysisConstants::PositionStride <= PCGComputeConstants::MaxCounterSlotStride);
static_assert(PCGSMSpawnerAnalysisConstants::HashedCounterStride <= PCGComputeConstants::MaxCounterSlotStride);

FPCGCullingCellStorage UPCGSMSpawnerAnalysisKernel::GetCullingCellStorage(UPCGDataBinding* InBinding, TSharedPtr<const FPCGDataCollectionDesc> InInputDesc) const
{
	return PCGComputeHelpers::GetOrComputeCullingCellStorage(InBinding, GetSettings(), GetCullingCellExtent(), GetNumValues(InBinding, InInputDesc));
}

int32 UPCGSMSpawnerAnalysisKernel::ComputeNumCountersRequired(UPCGDataBinding* InBinding, TSharedPtr<const FPCGDataCollectionDesc> InInputDesc) const
{
	const int32 NumValues = Super::ComputeNumCountersRequired(InBinding, InInputDesc);
	return GetCullingCellStorage(InBinding, InInputDesc).GetNumCounterSlots(NumValues);
}

TSharedPtr<const FPCGDataCollectionDesc> UPCGSMSpawnerAnalysisKernel::ComputeOutputBindingDataDesc(FName InOutputPinLabel, UPCGDataBinding* InBinding) const
{
	check(InBinding);

	const FPCGKernelPin InputKernelPin(GetKernelIndex(), PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);
	const TSharedPtr<const FPCGDataCollectionDesc> InputDesc = InBinding->ComputeKernelPinDataDesc(InputKernelPin);
	if (!ensure(InputDesc))
	{
		return nullptr;
	}

	const bool bAttributePresent = InBinding->GetAttributeId(AttributeName, EPCGKernelAttributeType::StringKey) != INDEX_NONE || InBinding->GetAttributeId(AttributeName, EPCGKernelAttributeType::Int) != INDEX_NONE;
	const int32 NumValues = bAttributePresent ? GetNumValues(InBinding, InputDesc) : 0;
	const FPCGCullingCellStorage Storage = GetCullingCellStorage(InBinding, InputDesc);
	const int32 NumCounterSlots = Storage.GetNumCounterSlots(NumValues);

	if (InOutputPinLabel == PCGPinConstants::DefaultOutputLabel)
	{
		// Dense counters keep the base layout. Hashed counters are (value key, cell id, count) triplets per slot, keys written on first insertion.
		if (!Storage.IsHashed() || NumValues <= 0)
		{
			return Super::ComputeOutputBindingDataDesc(InOutputPinLabel, InBinding);
		}

		TSharedPtr<FPCGDataCollectionDesc> OutDataDesc = FPCGDataCollectionDesc::MakeShared();

		if (bOutputRawBuffer)
		{
			OutDataDesc->GetDataDescriptionsMutable().Emplace(FPCGDataTypeInfoRawBuffer::AsId(), NumCounterSlots * PCGSMSpawnerAnalysisConstants::HashedCounterStride);
		}
		else
		{
			FPCGDataDesc& CountDataDesc = OutDataDesc->GetDataDescriptionsMutable().Emplace_GetRef(EPCGDataType::Param, NumCounterSlots);
			CountDataDesc.AddAttribute(FPCGKernelAttributeKey(PCGAttributeAnalysisKernelConstants::ValueAttributeName, EPCGKernelAttributeType::Int), InBinding);
			CountDataDesc.AddAttribute(FPCGKernelAttributeKey(PCGAttributeAnalysisKernelConstants::ValueCountAttributeName, EPCGKernelAttributeType::Int), InBinding);
			CountDataDesc.AddAttribute(FPCGKernelAttributeKey(PCGSMSpawnerAnalysisConstants::CellIdAttributeName, EPCGKernelAttributeType::Int), InBinding);
		}

		return OutDataDesc;
	}

	if (InOutputPinLabel == PCGSMSpawnerAnalysisConstants::CullingCellMinMaxPositionsPinLabel)
	{
		TSharedPtr<FPCGDataCollectionDesc> OutDataDesc = FPCGDataCollectionDesc::MakeShared();

		// PositionStride uints per counter slot: MinX, MinY, MinZ, MaxX, MaxY, MaxZ. One placeholder slot when the selector attribute is absent (null counters output).
		OutDataDesc->GetDataDescriptionsMutable().Emplace(FPCGDataTypeInfoRawBuffer::AsId(), PCGSMSpawnerAnalysisConstants::PositionStride * (NumValues > 0 ? NumCounterSlots : 1));

		return OutDataDesc;
	}

	if (InOutputPinLabel == PCGSMSpawnerAnalysisConstants::CellHashTablePinLabel)
	{
		TSharedPtr<FPCGDataCollectionDesc> OutDataDesc = FPCGDataCollectionDesc::MakeShared();

		// One uint slot per hash table entry; a 1 element placeholder when dense or the selector attribute is absent (the kernels test the element count to detect the mode).
		OutDataDesc->GetDataDescriptionsMutable().Emplace(FPCGDataTypeInfoRawBuffer::AsId(), Storage.IsHashed() && NumValues > 0 ? Storage.HashTableSize : 1);

		return OutDataDesc;
	}

	return Super::ComputeOutputBindingDataDesc(InOutputPinLabel, InBinding);
}

void UPCGSMSpawnerAnalysisKernel::GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const
{
	Super::GetKernelAttributeKeys(OutKeys);

	if (!bOutputRawBuffer)
	{
		OutKeys.AddUnique(FPCGKernelAttributeKey(PCGSMSpawnerAnalysisConstants::CellIdAttributeName, EPCGKernelAttributeType::Int));
	}
}

bool UPCGSMSpawnerAnalysisKernel::DoesOutputPinRequireZeroInitialization(FName InOutputPinLabel) const
{
	return Super::DoesOutputPinRequireZeroInitialization(InOutputPinLabel)
		|| InOutputPinLabel == PCGSMSpawnerAnalysisConstants::CullingCellMinMaxPositionsPinLabel
		|| InOutputPinLabel == PCGSMSpawnerAnalysisConstants::CellHashTablePinLabel;
}

void UPCGSMSpawnerAnalysisKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	Super::GetOutputPins(OutPins);

	// Per-culling-cell min/max bounds: one entry per (primitive, culling cell).
	OutPins.Emplace(PCGSMSpawnerAnalysisConstants::CullingCellMinMaxPositionsPinLabel, FPCGDataTypeInfoRawBuffer::AsId());

	// Occupied (value, cell) slots when cells are hashed; the spawner kernel looks up its write slot in it.
	OutPins.Emplace(PCGSMSpawnerAnalysisConstants::CellHashTablePinLabel, FPCGDataTypeInfoRawBuffer::AsId());
}

#if WITH_EDITOR
UPCGComputeDataInterface* UPCGSMSpawnerAnalysisKernel::CreateOutputPinDataInterface(const PCGComputeHelpers::FCreateDataInterfaceParams& InParams) const
{
	check(InParams.Context);
	check(InParams.PinProperties);
	check(InParams.ObjectOuter);

	if (InParams.PinProperties->Label == PCGSMSpawnerAnalysisConstants::CellHashTablePinLabel)
	{
		UPCGHashTableDataInterface* HashTableDI = InParams.Context->NewObject_AnyThread<UPCGHashTableDataInterface>(InParams.ObjectOuter);
		HashTableDI->SetRequiresExport(InParams.bRequiresExport);
		HashTableDI->SetRequiresZeroInitialization(true);

		return HashTableDI;
	}

	return Super::CreateOutputPinDataInterface(InParams);
}

void UPCGSMSpawnerAnalysisKernel::CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalInputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	TObjectPtr<UPCGSMSpawnerAnalysisDataInterface> KernelDI = InOutContext.NewObject_AnyThread<UPCGSMSpawnerAnalysisDataInterface>(InObjectOuter);
	KernelDI->SetProducerKernel(this);
	KernelDI->SetAttributeToCountName(AttributeName);
	KernelDI->SetEmitPerDataCounts(bEmitPerDataCounts);
	KernelDI->SetOutputRawBuffer(bOutputRawBuffer);
	KernelDI->SetBucketingCellExtent(GetCullingCellExtent());
	KernelDI->SetMeshAttributeName(MeshAttributeName);

	OutDataInterfaces.Add(KernelDI);
}
#endif
