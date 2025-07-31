// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/Metadata/PCGMetadataPartitionKernel.h"

#include "PCGContext.h"
#include "PCGModule.h"
#include "PCGParamData.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Compute/BuiltInKernels/PCGCountUniqueAttributeValuesKernel.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Compute/DataInterfaces/Elements/PCGMetadataPartitionDataInterface.h"
#include "Compute/Elements/PCGComputeGraphElement.h"
#include "Elements/Metadata/PCGMetadataPartition.h"
#include "Graph/PCGGPUGraphCompilationContext.h"

#include "ShaderCompilerCore.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMetadataPartitionKernel)

#define LOCTEXT_NAMESPACE "PCGMetadataPartitionKernel"

bool UPCGMetadataPartitionKernel::IsKernelDataValid(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMetadataPartitionKernel::IsKernelDataValid);

	if (!Super::IsKernelDataValid(InContext))
	{
		return false;
	}

	FPCGComputeGraphContext* Context = InContext->IsComputeContext() ? static_cast<FPCGComputeGraphContext*>(InContext) : nullptr;

	if (Context && Context->DataBinding)
	{
		const UPCGMetadataPartitionSettings* MPSettings = CastChecked<UPCGMetadataPartitionSettings>(GetSettings());
		const FName AttributeName = MPSettings->PartitionAttributeSelectors[0].GetAttributeName();

		const FPCGDataCollectionDesc* InputDesc = Context->DataBinding->GetCachedKernelPinDataDesc(this, PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);

		if (!ensure(InputDesc))
		{
			return false;
		}

		FPCGKernelAttributeDesc AttributeDesc;
		bool bConflictingTypesInData = false;
		bool bPresentOnAllData = false;
		InputDesc->GetAttributeDesc(AttributeName, AttributeDesc, bConflictingTypesInData, bPresentOnAllData);

		if (!bPresentOnAllData)
		{
			if (!InputDesc->DataDescs.IsEmpty())
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, GetSettings(), FText::Format(
					LOCTEXT("PartitionAttributeMissing", "Partition attribute was not present on all incoming data."),
					FText::FromName(AttributeName)));
			}

			return false;
		}

		if (bConflictingTypesInData)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, GetSettings(), FText::Format(
				LOCTEXT("PartitionAttributeTypeConflict", "Attribute '{0}' encountered with multiple different types in input data."),
				FText::FromName(AttributeName)));
			return false;
		}

		if (AttributeDesc.AttributeKey.Type != EPCGKernelAttributeType::StringKey)
		{
			PCG_KERNEL_VALIDATION_ERR(Context, GetSettings(), FText::Format(
				LOCTEXT("PartitionAttributeTypeInvalid", "Attribute '{0}' not usable for partitioning, only attributes of type String Key are currently supported."),
				FText::FromName(AttributeName)));
			return false;
		}
	}

	return true;
}

bool UPCGMetadataPartitionKernel::ComputeOutputBindingDataDesc(const UPCGComputeGraph* InGraph, FName InOutputPinLabel, UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const
{
	check(InGraph);
	check(InBinding);

	const UPCGMetadataPartitionSettings* MPSettings = CastChecked<UPCGMetadataPartitionSettings>(GetSettings());

	// Code assumes single output pin.
	if (!ensure(InOutputPinLabel == PCGPinConstants::DefaultOutputLabel))
	{
		return false;
	}

	FPCGDataCollectionDesc InputPinDesc;
	const FPCGKernelPin InputKernelPin(KernelIndex, PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);
	ensure(InBinding->ComputeKernelPinDataDesc(InputKernelPin, &InputPinDesc));

	if (InputPinDesc.DataDescs.IsEmpty())
	{
		UE_LOG(LogPCG, Verbose, TEXT("UPCGMetadataPartitionKernel: No analysis data found from count kernel."));
		return true;
	}

	const TArray<int32> AnalysisDataIndices = InBinding->GetPinInputDataIndices(this, PCGMetadataPartitionConstants::ElementCountsPinLabel);

	if (AnalysisDataIndices.Num() != InputPinDesc.DataDescs.Num())
	{
		UE_LOG(LogPCG, Error, TEXT("UPCGMetadataPartitionKernel: Number of received analysis data items (%d) does not match input data count (%d)."),
			AnalysisDataIndices.Num(), InputPinDesc.DataDescs.Num());
		return true;
	}

	if (AnalysisDataIndices.IsEmpty())
	{
		return true;
	}

	// Expect analysis data produced for each input data item (indexing below depends on it).
	if (!ensure(AnalysisDataIndices.Num() == InputPinDesc.DataDescs.Num()))
	{
		return true;
	}

	bool bAllReadBack = true;

	for (int32 AnalysisDataIndex : AnalysisDataIndices)
	{
		// Readback analysis data - poll until readback complete (return true).
		if (!InBinding->ReadbackInputDataToCPU(AnalysisDataIndex))
		{
			bAllReadBack = false;
		}
	}

	if (!bAllReadBack)
	{
		return false;
	}

	FPCGDataCollectionDesc PinDesc;

	for (int32 DataIndex = 0; DataIndex < InBinding->InputDataCollection.TaggedData.Num(); ++DataIndex)
	{
		const int32 AnalysisDataIndex = AnalysisDataIndices[DataIndex];
		
		check(InBinding->InputDataCollection.TaggedData.IsValidIndex(AnalysisDataIndex));

		const UPCGParamData* AnalysisResultsData = Cast<UPCGParamData>(InBinding->InputDataCollection.TaggedData[AnalysisDataIndex].Data);
		const UPCGMetadata* AnalysisMetadata = AnalysisResultsData ? AnalysisResultsData->ConstMetadata() : nullptr;

		const FPCGMetadataAttributeBase* AnalysisCountAttributeBase = AnalysisMetadata ? AnalysisMetadata->GetConstAttribute(PCGCountUniqueAttributeValuesConstants::ValueCountAttributeName) : nullptr;

		TArray<uint32> AttributeValueToCount;

		if (AnalysisCountAttributeBase && AnalysisCountAttributeBase->GetTypeId() == PCG::Private::MetadataTypes<int32>::Id)
		{
			const FPCGMetadataAttribute<int32>* CountAttribute = static_cast<const FPCGMetadataAttribute<int32>*>(AnalysisCountAttributeBase);

			const int32 NumElements = AnalysisMetadata->GetItemCountForChild();

			AttributeValueToCount.Reserve(NumElements);

			// TODO: Range based get would scale better.
			for (int64 MetadataKey = 0; MetadataKey < NumElements; ++MetadataKey)
			{
				AttributeValueToCount.Add(CountAttribute->GetValue(MetadataKey));
			}
		}
		else
		{
			UE_LOG(LogPCG, Warning, TEXT("No analysis data received by static mesh spawner kernel, worst case instance allocations will be made."));

			if (InBinding->InputDataCollection.TaggedData[AnalysisDataIndex].Data->IsA<UPCGProxyForGPUData>())
			{
				UE_LOG(LogPCG, Error, TEXT("Data was not read back."));
			}

			return true;
		}

		const int32 PartitionAttributeId = InBinding->GetAttributeId(MPSettings->PartitionAttributeSelectors[0].GetAttributeName(), EPCGKernelAttributeType::StringKey);

		for (int32 Value = 0; Value < AttributeValueToCount.Num(); ++Value)
		{
			if (AttributeValueToCount[Value] > 0)
			{
				FPCGDataDesc& DataDesc = PinDesc.DataDescs.Emplace_GetRef();
				DataDesc.Type = EPCGDataType::Point;
				DataDesc.ElementCount = AttributeValueToCount[Value];
				DataDesc.AttributeDescs.Append(InputPinDesc.DataDescs[DataIndex].AttributeDescs);
				DataDesc.AllocateProperties(InputPinDesc.DataDescs[DataIndex].GetAllocatedProperties());

				for (FPCGKernelAttributeDesc& AttributeDesc : DataDesc.AttributeDescs)
				{
					if (AttributeDesc.AttributeId == PartitionAttributeId)
					{
						// By definition each data emitted by the partition node will have a single value for this attribute.
						AttributeDesc.SetStringKeys(MakeConstArrayView(&Value, 1));
						break;
					}
				}
			}
		}
	}

	// Add output attribute (partition index).
	if (MPSettings->bAssignIndexPartition)
	{
		PinDesc.AddAttributeToAllData(FPCGKernelAttributeKey(MPSettings->PartitionIndexAttributeName, EPCGKernelAttributeType::Int), InBinding);
	}

	OutDataDesc = MoveTemp(PinDesc);

	return true;
}

int UPCGMetadataPartitionKernel::ComputeThreadCount(const UPCGDataBinding* InBinding) const
{
	const FPCGDataCollectionDesc* OutputPinDesc = InBinding->GetCachedKernelPinDataDesc(this, PCGPinConstants::DefaultOutputLabel, /*bIsInput=*/false);
	return ensure(OutputPinDesc) ? OutputPinDesc->ComputeDataElementCount(EPCGDataType::Point) : 0;
}

#if WITH_EDITOR
FString UPCGMetadataPartitionKernel::GetCookedSource(FPCGGPUCompilationContext& InOutContext) const
{
	FString TemplateFile;
	ensure(LoadShaderSourceFile(TEXT("/Plugin/PCG/Private/Elements/PCGMetadataPartition.usf"), EShaderPlatform::SP_PCD3D_SM5, &TemplateFile, nullptr));
	return TemplateFile;
}

void UPCGMetadataPartitionKernel::CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalInputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	TObjectPtr<UPCGMetadataPartitionDataInterface> NodeDI = InOutContext.NewObject_AnyThread<UPCGMetadataPartitionDataInterface>(InObjectOuter);
	NodeDI->ProducerKernel = this;
	OutDataInterfaces.Add(NodeDI);
}
#endif

void UPCGMetadataPartitionKernel::GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const
{
	const UPCGMetadataPartitionSettings* MPSettings = CastChecked<UPCGMetadataPartitionSettings>(GetSettings());

	// Register the attributes this node reads or writes for which we know the attribute type. Currently
	// only StringKey attributes can be partitioned when executing on GPU, so declare the attribute here
	// rather than doing work to resolve at runtime.
	for (const FPCGAttributePropertyInputSelector& Selector : MPSettings->PartitionAttributeSelectors)
	{
		if (Selector.IsBasicAttribute())
		{
			OutKeys.Add(FPCGKernelAttributeKey(Selector.GetAttributeName(), EPCGKernelAttributeType::StringKey));
		}
	}

	// Register output attribute created by this node.
	if (MPSettings->bAssignIndexPartition)
	{
		OutKeys.AddUnique(FPCGKernelAttributeKey(MPSettings->PartitionIndexAttributeName, EPCGKernelAttributeType::Int));
	}
}

void UPCGMetadataPartitionKernel::GetInputPins(TArray<FPCGPinProperties>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point);
	OutPins.Emplace(PCGMetadataPartitionConstants::ElementCountsPinLabel, EPCGDataType::Param);
}

void UPCGMetadataPartitionKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
}

#if WITH_EDITOR
bool UPCGMetadataPartitionKernel::PerformStaticValidation()
{
	if (!Super::PerformStaticValidation())
	{
		return false;
	}
	
	const UPCGMetadataPartitionSettings* MPSettings = CastChecked<UPCGMetadataPartitionSettings>(GetSettings());

	if (MPSettings->PartitionAttributeSelectors.Num() != 1)
	{
#if PCG_KERNEL_LOGGING_ENABLED
		StaticLogEntries.Emplace(LOCTEXT("MustProvideOnePartitionAttribute", "GPU implementation currently only supports a single partition attribute."), EPCGKernelLogVerbosity::Error);
#endif
		return false;
	}

	if (!MPSettings->PartitionAttributeSelectors[0].IsBasicAttribute())
	{
#if PCG_KERNEL_LOGGING_ENABLED
		StaticLogEntries.Emplace(LOCTEXT("OnlyBasicAttributesSupported", "GPU implementation currently only supports basic attributes."), EPCGKernelLogVerbosity::Error);
#endif
		return false;
	}

	return true;
}
#endif

#undef LOCTEXT_NAMESPACE
