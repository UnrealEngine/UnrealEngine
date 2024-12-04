// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/Metadata/PCGMetadataPartition.h"

#include "PCGContext.h"
#include "PCGCustomVersion.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/Elements/PCGComputeGraphElement.h"
#include "Compute/DataInterfaces/Elements/PCGMetadataPartitionDataInterface.h"
#include "Graph/PCGGPUGraphCompilationContext.h"
#include "Helpers/PCGHelpers.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttribute.h"
#include "Metadata/PCGMetadataPartitionCommon.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "Utils/PCGLogErrors.h"

#include "ShaderCompilerCore.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMetadataPartition)

#define LOCTEXT_NAMESPACE "PCGMetadataPartitionElement"

namespace PCGMetadataPartitionSettings
{
	static TCHAR const* TemplateFilePath = TEXT("/Plugin/PCG/Private/Elements/PCGMetadataPartition.usf");
}

TArray<FPCGPinProperties> UPCGMetadataPartitionSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Any);

	return PinProperties;
}

FPCGElementPtr UPCGMetadataPartitionSettings::CreateElement() const
{
	return MakeShared<FPCGMetadataPartitionElement>();
}

void UPCGMetadataPartitionSettings::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITOR
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (PartitionAttribute_DEPRECATED != NAME_None)
	{
		PartitionAttributeSelectors.Empty();
		PartitionAttributeSelectors.Emplace_GetRef().SetAttributeName(PartitionAttribute_DEPRECATED);
		PartitionAttribute_DEPRECATED = NAME_None;
	}

	if (PartitionAttributeSource_DEPRECATED != FPCGAttributePropertyInputSelector())
	{
		PartitionAttributeSelectors.Empty();
		PartitionAttributeSelectors.Emplace(PartitionAttributeSource_DEPRECATED);
		PartitionAttributeSource_DEPRECATED = FPCGAttributePropertyInputSelector();
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif // WITH_EDITOR
}

bool UPCGMetadataPartitionSettings::IsKernelValid(FPCGContext* InContext, bool bQuiet) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMetadataPartitionSettings::IsKernelValid);
	check(InContext);

	if (!Super::IsKernelValid(InContext, bQuiet))
	{
		return false;
	}

	if (PartitionAttributeSelectors.Num() != 1)
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, this, bQuiet, LOCTEXT("MustProvideOnePartitionAttribute", "GPU implementation currently only supports a single partition attribute."));
		return false;
	}

	if (!PartitionAttributeSelectors[0].IsBasicAttribute())
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, this, bQuiet, LOCTEXT("OnlyBasicAttributesSupported", "GPU implementation currently only supports basic attributes."));
		return false;
	}

	FPCGComputeGraphContext* Context = InContext->IsComputeContext() ? static_cast<FPCGComputeGraphContext*>(InContext) : nullptr;

	if (Context && Context->DataBinding)
	{
		const UPCGNode* Node = CastChecked<UPCGNode>(GetOuter());
		const UPCGPin* InputPin = Node->GetInputPin(PCGPinConstants::DefaultInputLabel);

		FName AttributeName = PartitionAttributeSelectors[0].GetAttributeName();

		if (ensure(InputPin))
		{
			FPCGDataCollectionDesc CollectionDesc = PCGDataForGPUHelpers::ComputeInputPinDataDesc(InputPin, Context->DataBinding.Get());

			FPCGKernelAttributeDesc AttributeDesc;
			bool bConflictingTypesInData = false;
			const bool bAttributePresent = CollectionDesc.GetAttributeDesc(AttributeName, AttributeDesc, bConflictingTypesInData);

			if (!bAttributePresent)
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, this, bQuiet, LOCTEXT("MustProvideOnePartitionAttribute", "GPU implementation currently only supports a single partition attribute."));
				return false;
			}

			if (bConflictingTypesInData)
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, this, bQuiet,
					FText::Format(LOCTEXT("PartitionAttributeTypeConflict", "Attribute '{0}' encountered with multiple different types in input data."), FText::FromName(AttributeName)));
				return false;
			}

			if (AttributeDesc.Type != EPCGKernelAttributeType::StringKey)
			{
				PCG_KERNEL_VALIDATION_ERR(Context, this, bQuiet, FText::Format(
					LOCTEXT("PartitionAttributeTypeInvalid", "Attribute '{0}' not usable for partitioning, only attributes of type String Key are currently supported."),
					FText::FromName(AttributeName)));
				return false;
			}
		}
	}

	return true;
}

FString UPCGMetadataPartitionSettings::GetCookedKernelSource(const FPCGKernelAttributeTable& InAttributeStaticTable) const
{
	FString TemplateFile;
	ensure(LoadShaderSourceFile(PCGMetadataPartitionSettings::TemplateFilePath, EShaderPlatform::SP_PCD3D_SM5, &TemplateFile, nullptr));

	return TemplateFile;
}

void UPCGMetadataPartitionSettings::GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const
{
	// Register the attributes this node reads or writes for which we know the attribute type. Currently
	// only StringKey attributes can be partitioned when executing on GPU, so declare the attribute here
	// rather than doing work to resolve at runtime.
	for (const FPCGAttributePropertyInputSelector& Selector : PartitionAttributeSelectors)
	{
		if (Selector.IsBasicAttribute())
		{
			OutKeys.Add(FPCGKernelAttributeKey(Selector.GetAttributeName(), EPCGKernelAttributeType::StringKey));
		}
	}

	// Register output attribute created by this node.
	if (bAssignIndexPartition)
	{
		OutKeys.AddUnique(FPCGKernelAttributeKey(PartitionIndexAttributeName, EPCGKernelAttributeType::Int));
	}
}

int UPCGMetadataPartitionSettings::ComputeKernelThreadCount(const UPCGDataBinding* Binding) const
{
	const UPCGNode* Node = CastChecked<UPCGNode>(GetOuter());
	const UPCGPin* Pin = Node->GetInputPin(PCGPinConstants::DefaultInputLabel);

	return PCGDataForGPUHelpers::ComputeInputPinDataDesc(Pin, Binding).ComputeDataElementCount(EPCGDataType::Point);
}

bool UPCGMetadataPartitionSettings::ComputeOutputPinDataDesc(const UPCGPin* OutputPin, const UPCGDataBinding* Binding, FPCGDataCollectionDesc& OutDesc) const
{
	check(OutputPin);
	check(Binding);

	if (!ensure(OutputPin->Properties.Label == PCGPinConstants::DefaultOutputLabel))
	{
		return false;
	}

	// First inspect data coming from CPU. Will return description if this node is a CPU node or in a different compute graph.
	if (Binding->ComputeCPUOutputPinDataDesc(OutputPin, OutDesc))
	{
		return true;
	}

	const FPCGDataCollectionDesc InputPinDesc = PCGDataForGPUHelpers::ComputeInputPinDataDesc(this, PCGPinConstants::DefaultInputLabel, Binding);

	const int32 PartitionAttributeId = Binding->GetAttributeId(PartitionAttributeSelectors[0].GetAttributeName(), EPCGKernelAttributeType::StringKey);

	FPCGDataCollectionDesc OutputPinDesc;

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
				FPCGDataDesc& Desc = OutputPinDesc.DataDescs.Add_GetRef(InputData);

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
	if (bAssignIndexPartition)
	{
		OutputPinDesc.AddAttributeToAllData(FPCGKernelAttributeKey(PartitionIndexAttributeName, EPCGKernelAttributeType::Int), Binding);
	}

	OutDesc = OutputPinDesc;

	return true;
}

#if WITH_EDITOR
void UPCGMetadataPartitionSettings::CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalInputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	TObjectPtr<UPCGMetadataPartitionDataInterface> NodeDI = InOutContext.NewObject_AnyThread<UPCGMetadataPartitionDataInterface>(InObjectOuter);
	NodeDI->Settings = this;
	OutDataInterfaces.Add(NodeDI);
}

void UPCGMetadataPartitionSettings::ApplyDeprecation(UPCGNode* InOutNode)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (DataVersion < FPCGCustomVersion::AttributesAndTagsCanContainSpaces)
	{
		bTokenizeOnWhiteSpace = true;
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	Super::ApplyDeprecation(InOutNode);
}
#endif // WITH_EDITOR

FString UPCGMetadataPartitionSettings::GetAdditionalTitleInformation() const
{
#if WITH_EDITOR
	if (IsPropertyOverriddenByPin(GET_MEMBER_NAME_CHECKED(UPCGMetadataPartitionSettings, PartitionAttributeNames)))
	{
		return FString();
	}
	else
#endif
	{
		if (PartitionAttributeSelectors.IsEmpty())
		{
			return FString();
		}

		FString OutString = PartitionAttributeSelectors[0].GetDisplayText().ToString();
		for (int I = 1; I < PartitionAttributeSelectors.Num(); ++I)
		{
			OutString += ", " + PartitionAttributeSelectors[I].GetDisplayText().ToString();
		}

		return OutString;
	}
}

bool FPCGMetadataPartitionElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMetadataPartitionElement::Execute);
	check(Context);

	const UPCGMetadataPartitionSettings* Settings = Context->GetInputSettings<UPCGMetadataPartitionSettings>();
	check(Settings);

	// TODO: This is a temporary solution for overrides until arrays are supported
	TArray<FPCGAttributePropertyInputSelector> OverriddenSelectors;

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const TArray<FString> AttributeNames = Settings->bTokenizeOnWhiteSpace
		? PCGHelpers::GetStringArrayFromCommaSeparatedString(Settings->PartitionAttributeNames, Context)
		: PCGHelpers::GetStringArrayFromCommaSeparatedList(Settings->PartitionAttributeNames);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	// If the names are overridden by the user, generate the selectors with them
	OverriddenSelectors.Reserve(AttributeNames.Num());
	for (const FString& AttributeName : AttributeNames)
	{
		OverriddenSelectors.Emplace_GetRef().Update(AttributeName);
	}

	const TArray<FPCGAttributePropertyInputSelector>& ActiveSelectors = OverriddenSelectors.IsEmpty() ? Settings->PartitionAttributeSelectors : OverriddenSelectors;

	TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;

	TArray<FPCGAttributePropertySelector> PartitionAttributeSources;
	PartitionAttributeSources.SetNum(ActiveSelectors.Num());

	if (PartitionAttributeSources.IsEmpty())
	{
		Outputs = Inputs;
		return true;
	}

	const bool bAssignIndexPartition = Settings->bAssignIndexPartition;
	// bDoNotPartition is only exposed to the user if bAssignIndexPartition is true, so make sure that this condition is respected
	// as no partition and no assign index is a trivial operation.
	const bool bDoPartition = !bAssignIndexPartition || !Settings->bDoNotPartition;

	for (const FPCGTaggedData& Input : Inputs)
	{
		const UPCGData* InData = Input.Data;

		for (int32 i = 0; i < PartitionAttributeSources.Num(); ++i)
		{
			PartitionAttributeSources[i] = static_cast<FPCGAttributePropertySelector>(ActiveSelectors[i].CopyAndFixLast(InData));
		}

		if (bDoPartition)
		{
			TArray<UPCGData*> PartitionDataArray = PCGMetadataPartitionCommon::AttributePartition(InData, PartitionAttributeSources, Context);

			for (int32 i = 0; i < PartitionDataArray.Num(); ++i)
			{
				UPCGData* PartitionData = PartitionDataArray[i];
				// By construction, it must be valid
				check(PartitionData);

				FPCGTaggedData& Output = Outputs.Add_GetRef(Input);
				Output.Data = PartitionData;

				if (bAssignIndexPartition)
				{
					UPCGMetadata* Metadata = PartitionData->MutableMetadata();
					if (ensure(Metadata))
					{
						Metadata->CreateAttribute<int32>(Settings->PartitionIndexAttributeName, i, /*bAllowInterpolation=*/false, /*bOverrideParent=*/true);
					}
				}
			}
		}
		else
		{
			const TArray<TArray<int32>> PartitionDataArray = PCGMetadataPartitionCommon::AttributeGenericPartition(InData, PartitionAttributeSources, Context);
			FPCGTaggedData& Output = Outputs.Add_GetRef(Input);

			if (PartitionDataArray.IsEmpty())
			{
				continue;
			}

			UPCGData* OutputData = InData->DuplicateData(Context);
			check(OutputData);
			UPCGMetadata* Metadata = OutputData->MutableMetadata();
			check(Metadata);

			FPCGMetadataAttributeBase* AttributePartitionIndex = Metadata->CreateAttribute<int32>(Settings->PartitionIndexAttributeName, 0, /*bAllowInterpolation=*/false, /*bOverrideParent=*/true);
			if (!AttributePartitionIndex)
			{
				PCGLog::Metadata::LogFailToCreateAttributeError<int32>(Settings->PartitionIndexAttributeName, Context);
				continue;
			}

			const FPCGAttributePropertySelector Selector = FPCGAttributePropertySelector::CreateAttributeSelector(Settings->PartitionIndexAttributeName);
			TUniquePtr<IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateAccessor(OutputData, Selector);
			TUniquePtr<IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateKeys(OutputData, Selector);

			// Attribute exists, so Accessor and keys should exist
			if (!ensure(Accessor && Keys))
			{
				continue;
			}

			// Flatten the array to write it in one go.
			TArray<int32> AllIndexes;
			AllIndexes.SetNumUninitialized(Keys->GetNum());

			for (int32 i = 0; i < PartitionDataArray.Num(); ++i)
			{
				for (int32 j : PartitionDataArray[i])
				{
					AllIndexes[j] = i;
				}
			}

			Accessor->SetRange<int32>(AllIndexes, 0, *Keys);
			Output.Data = OutputData;
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
