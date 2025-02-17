// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/Metadata/PCGMetadataPartitionKernel.h"

#include "PCGContext.h"
#include "PCGModule.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Compute/DataInterfaces/Elements/PCGMetadataPartitionDataInterface.h"
#include "Compute/Elements/PCGComputeGraphElement.h"
#include "Elements/Metadata/PCGMetadataPartition.h"
#include "Graph/PCGGPUGraphCompilationContext.h"

#include "ShaderCompilerCore.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMetadataPartitionKernel)

#define LOCTEXT_NAMESPACE "PCGMetadataPartitionKernel"

void UPCGMetadataPartitionKernel::Initialize(const UPCGMetadataPartitionSettings* InSettings, bool bLogDescriptions)
{
	Super::Initialize(bLogDescriptions);

	Settings = InSettings;
}

const UPCGSettings* UPCGMetadataPartitionKernel::GetSettings() const
{
	return Settings;
}

bool UPCGMetadataPartitionKernel::IsKernelValid(FPCGContext* InContext, bool bQuiet) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMetadataPartitionKernel::IsKernelValid);

	if (!Super::IsKernelValid(InContext, bQuiet) || !ensure(Settings))
	{
		return false;
	}

	if (!ValidatePCGNode(InContext, bQuiet, Cast<UPCGSettings>(Settings)))
	{
		return false;
	}

	if (Settings->PartitionAttributeSelectors.Num() != 1)
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, LOCTEXT("MustProvideOnePartitionAttribute", "GPU implementation currently only supports a single partition attribute."));
		return false;
	}

	if (!Settings->PartitionAttributeSelectors[0].IsBasicAttribute())
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, LOCTEXT("OnlyBasicAttributesSupported", "GPU implementation currently only supports basic attributes."));
		return false;
	}

	FPCGComputeGraphContext* Context = InContext->IsComputeContext() ? static_cast<FPCGComputeGraphContext*>(InContext) : nullptr;

	if (Context && Context->DataBinding)
	{
		const FName AttributeName = Settings->PartitionAttributeSelectors[0].GetAttributeName();

		FPCGDataCollectionDesc InputDesc;
		ensure(Context->DataBinding->GetKernelPinDataDesc_GameThread(this, PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true, InputDesc));

		FPCGKernelAttributeDesc AttributeDesc;
		bool bConflictingTypesInData = false;
		const bool bAttributePresent = InputDesc.GetAttributeDesc(AttributeName, AttributeDesc, bConflictingTypesInData);

		if (!bAttributePresent)
		{
			if (!InputDesc.DataDescs.IsEmpty())
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(
					LOCTEXT("PartitionAttributeMissing", "Partition attribute was not present in GPU data."),
					FText::FromName(AttributeName)));
			}

			return false;
		}

		if (bConflictingTypesInData)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(
				LOCTEXT("PartitionAttributeTypeConflict", "Attribute '{0}' encountered with multiple different types in input data."),
				FText::FromName(AttributeName)));
			return false;
		}

		if (AttributeDesc.Type != EPCGKernelAttributeType::StringKey)
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, bQuiet, FText::Format(
				LOCTEXT("PartitionAttributeTypeInvalid", "Attribute '{0}' not usable for partitioning, only attributes of type String Key are currently supported."),
				FText::FromName(AttributeName)));
			return false;
		}
	}

	return true;
}

bool UPCGMetadataPartitionKernel::ComputeOutputBindingDataDesc(const UPCGComputeGraph* InGraph, FName InOutputPinLabel, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const
{
	check(InGraph);
	check(InBinding);

	// Code assumes single output pin.
	if (!ensure(InOutputPinLabel == PCGPinConstants::DefaultOutputLabel))
	{
		return false;
	}

	FPCGDataCollectionDesc InputPinDesc;
	ensure(InBinding->GetKernelPinDataDesc_GameThread(this, PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true, InputPinDesc));

	const int32 PartitionAttributeId = InBinding->GetAttributeId(Settings->PartitionAttributeSelectors[0].GetAttributeName(), EPCGKernelAttributeType::StringKey);

	FPCGDataCollectionDesc PinDesc;

	// Emit a point data for each potential partition.
	if (PartitionAttributeId != INDEX_NONE)
	{
		TArray<int32> UniqueStringKeyValues;
		InputPinDesc.GetUniqueStringKeyValues(PartitionAttributeId, UniqueStringKeyValues);

		for (const FPCGDataDesc& InputData : InputPinDesc.DataDescs)
		{
			// Before execution we don't know what string key value each attribute has, so we have to assume worst case - could be up to N points in M partitions.
			for (int32 StringKeyValue : UniqueStringKeyValues)
			{
				FPCGDataDesc& Desc = PinDesc.DataDescs.Add_GetRef(InputData);

				// Set the unique string keys to reflect the partition operation.
				for (FPCGKernelAttributeDesc& AttrDesc : Desc.AttributeDescs)
				{
					if (AttrDesc.Index == PartitionAttributeId)
					{
						AttrDesc.SetStringKeys(MakeArrayView(&StringKeyValue, 1));
						break;
					}
				}
			}
		}
	}

	// Add output attribute (partition index).
	if (Settings->bAssignIndexPartition)
	{
		PinDesc.AddAttributeToAllData(FPCGKernelAttributeKey(Settings->PartitionIndexAttributeName, EPCGKernelAttributeType::Int), InBinding);
	}

	OutDataDesc = MoveTemp(PinDesc);
	return true;
}

int UPCGMetadataPartitionKernel::ComputeThreadCount(const UPCGDataBinding* InBinding) const
{
	FPCGDataCollectionDesc InputPinDesc;
	ensure(InBinding->GetKernelPinDataDesc_GameThread(this, PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true, InputPinDesc));

	return InputPinDesc.ComputeDataElementCount(EPCGDataType::Point);
}

#if WITH_EDITOR
FString UPCGMetadataPartitionKernel::GetCookedSource(const UPCGComputeGraph* InComputeGraph) const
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
	// Register the attributes this node reads or writes for which we know the attribute type. Currently
	// only StringKey attributes can be partitioned when executing on GPU, so declare the attribute here
	// rather than doing work to resolve at runtime.
	for (const FPCGAttributePropertyInputSelector& Selector : Settings->PartitionAttributeSelectors)
	{
		if (Selector.IsBasicAttribute())
		{
			OutKeys.Add(FPCGKernelAttributeKey(Selector.GetAttributeName(), EPCGKernelAttributeType::StringKey));
		}
	}

	// Register output attribute created by this node.
	if (Settings->bAssignIndexPartition)
	{
		OutKeys.AddUnique(FPCGKernelAttributeKey(Settings->PartitionIndexAttributeName, EPCGKernelAttributeType::Int));
	}
}

void UPCGMetadataPartitionKernel::GetInputPins(TArray<FPCGPinProperties>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point);
}

void UPCGMetadataPartitionKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
}

#undef LOCTEXT_NAMESPACE
