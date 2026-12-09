// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMeshSpawnerKernel.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGModule.h"
#include "PCGParamData.h"
#include "Components/PCGProceduralISMComponent.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Compute/BuiltInKernels/PCGCountUniqueAttributeValuesKernel.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Compute/Data/PCGRawBufferData.h"
#include "Compute/DataInterfaces/PCGInstanceDataInterface.h"
#include "Compute/DataInterfaces/Elements/PCGMeshSpawnerDataInterface.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "Graph/PCGGPUGraphCompilationContext.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorByAttributeStruct.h"
#include "MeshSelectors/PCGMeshSelectorPrimitiveDataStruct.h"
#include "MeshSelectors/PCGMeshSelectorSimpleStruct.h"
#include "MeshSelectors/PCGMeshSelectorStruct.h"
#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"

#include "ShaderCompilerCore.h"
#include "Engine/StaticMesh.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSpawnerKernel)

#define LOCTEXT_NAMESPACE "PCGMeshSpawnerKernel"

namespace PCGMeshSpawnerKernel
{
	static const FText NoMeshEntriesFormat = LOCTEXT("NoMeshEntries", "No mesh entries provided in mesh selector.");

	/** Collects the meshes InMeshSelector will spawn, and returns whether they are known from the settings alone. */
	static bool GatherMeshPaths(const TInstancedStruct<FPCGMeshSelectorStructBase>& InMeshSelector, TArray<FSoftObjectPath>& OutMeshPaths)
	{
		if (const FPCGMeshSelectorSimpleStruct* SelectorSimple = InMeshSelector.GetPtr<FPCGMeshSelectorSimpleStruct>())
		{
			if (SelectorSimple->Meshes.IsEmpty())
			{
				const FPCGMeshDescriptorWrapperBase* TemplateDescriptorPtr = SelectorSimple->TemplateDescriptor.GetPtr<FPCGMeshDescriptorWrapperBase>();
				if (!TemplateDescriptorPtr)
				{
					UE_LOGF(LogPCG, Verbose, "Mesh selector has no descriptor");
					return true;
				}

				OutMeshPaths.Add(TemplateDescriptorPtr->GetMeshPath());
			}
			else
			{
				OutMeshPaths.Append(SelectorSimple->Meshes);
			}

			return true;
		}

		if (const FPCGMeshSelectorWeightedStruct* SelectorWeighted = InMeshSelector.GetPtr<FPCGMeshSelectorWeightedStruct>())
		{
			OutMeshPaths.Reserve(SelectorWeighted->MeshEntries.Num());

			for (const FPCGMeshSelectorWeightedStructEntry& Entry : SelectorWeighted->MeshEntries)
			{
				if (const FPCGMeshDescriptorWrapperBase* Wrapper = Entry.Descriptor.GetPtr<FPCGMeshDescriptorWrapperBase>())
				{
					OutMeshPaths.Add(Wrapper->GetMeshPath());
				}
			}

			return true;
		}

		return false;
	}
}

TSharedPtr<const FPCGDataCollectionDesc> UPCGMeshSpawnerKernel::ComputeOutputBindingDataDesc(FName InOutputPinLabel, UPCGDataBinding* InBinding) const
{
	check(InBinding);

	// Code assumes single output pin.
	if (!ensure(InOutputPinLabel == PCGPinConstants::DefaultOutputLabel))
	{
		return nullptr;
	}

	// Forward data from In to Out.
	const FPCGKernelPin InputKernelPin(GetKernelIndex(), PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);
	const TSharedPtr<const FPCGDataCollectionDesc> InputDesc = InBinding->ComputeKernelPinDataDesc(InputKernelPin);

	TSharedPtr<FPCGDataCollectionDesc> OutDataDesc = FPCGDataCollectionDesc::MakeSharedFrom(InputDesc);

	// Add output attribute (selected mesh).
	{
		const UPCGMeshSpawnerSettingsBase* SMSettings = CastChecked<UPCGMeshSpawnerSettingsBase>(GetSettings());

		TArray<int32> UniqueStringKeys;
		TArray<FSoftObjectPath> MeshPaths;

		// Create unique value keys for the output string.
		if (PCGMeshSpawnerKernel::GatherMeshPaths(SMSettings->MeshSelector, MeshPaths))
		{
			for (const FSoftObjectPath& MeshPath : MeshPaths)
			{
				const FString Value = MeshPath.ToString();
				const int32 StringIndex = InBinding->GetStringTable().IndexOfByKey(Value);
				if (ensureAlways(StringIndex != INDEX_NONE))
				{
					UniqueStringKeys.AddUnique(StringIndex);
				}
			}

			OutDataDesc->AddAttributeToAllData(FPCGKernelAttributeKey(SMSettings->OutAttributeName, EPCGKernelAttributeType::StringKey), InBinding, &UniqueStringKeys);
		}
		else if (const FPCGMeshSelectorByAttributeStruct* SelectorByAttribute = SMSettings->MeshSelector.GetPtr<FPCGMeshSelectorByAttributeStruct>())
		{
			// By-attribute selection - pass on strings from input attribute.
			// Selectors that only resolve against input data, such as '@Last', do not name an attribute here.
			const FPCGAttributePropertyInputSelector& MeshAttribute = SelectorByAttribute->MeshAttribute;
			if (MeshAttribute.IsBasicAttribute() && !MeshAttribute.IsReservedAttribute())
			{
				const FName MeshAttributeName = MeshAttribute.GetAttributeName();

				TArray<int32> StringKeys;

				for (FPCGDataDesc& DataDesc : OutDataDesc->GetDataDescriptionsMutable())
				{
					StringKeys.Empty();

					for (const FPCGKernelAttributeDesc& AttrDesc : DataDesc.GetAttributeDescriptions())
					{
						if (AttrDesc.GetAttributeKey().GetIdentifier().Name == MeshAttributeName)
						{
							StringKeys = AttrDesc.GetUniqueStringKeys();
							break;
						}
					}

					for (int32 StringKey : StringKeys)
					{
						UniqueStringKeys.AddUnique(StringKey);
					}

					DataDesc.AddAttribute(FPCGKernelAttributeKey(SMSettings->OutAttributeName, EPCGKernelAttributeType::StringKey), InBinding, &StringKeys);
				}
			}
		}
		else if (const FPCGMeshSelectorPrimitiveDataStruct* SelectorPrimitiveData = SMSettings->MeshSelector.GetPtr<FPCGMeshSelectorPrimitiveDataStruct>())
		{
			TSharedPtr<FPCGContextHandle> ContextHandle = InBinding->GetContextHandle().Pin();
			FPCGContext* Context = ContextHandle ? ContextHandle->GetContext() : nullptr;

			// Collect output string keys from primitive table.
			const int32 PrimitiveTableIndex = InBinding->GetFirstInputDataIndex(this, PCGMeshSpawnerKernelConstants::PrimitiveTablePinLabel);
			const bool bIndexValid = InBinding->GetInputDataCollection().TaggedData.IsValidIndex(PrimitiveTableIndex);
			const UPCGParamData* PrimitiveData = bIndexValid ? Cast<UPCGParamData>(InBinding->GetInputDataCollection().TaggedData[PrimitiveTableIndex].Data) : nullptr;
			const UPCGMetadata* PrimitiveMetadata = PrimitiveData ? PrimitiveData->ConstMetadata() : nullptr;

			if (!PrimitiveMetadata)
			{
				PCG_KERNEL_VALIDATION_ERR(Context, SMSettings, LOCTEXT("NoPrimitiveData", "No primitive table data found, no primitives will spawn."));
				return OutDataDesc;
			}

			const FPCGMetadataAttributeBase* MeshAttributeBase = PrimitiveMetadata->GetConstAttribute(SelectorPrimitiveData->MeshAttribute);
			const bool bIsString = MeshAttributeBase && MeshAttributeBase->GetTypeId() == PCG::Private::MetadataTypes<FString>::Id;
			const bool bIsSoftObjectPath = MeshAttributeBase && MeshAttributeBase->GetTypeId() == PCG::Private::MetadataTypes<FSoftObjectPath>::Id;
			if (!MeshAttributeBase || (!bIsString && !bIsSoftObjectPath))
			{
				PCG_KERNEL_VALIDATION_WARN(Context, SMSettings,
					FText::Format(LOCTEXT("MeshAttributeInvalid", "Mesh attribute {0} not found in primitive table data, or is not of required type Soft Object Path or String."), FText::FromName(SelectorPrimitiveData->MeshAttribute)));
				return OutDataDesc;
			}

			const FPCGMetadataAttribute<FString>* MeshAttributeString = bIsString ? static_cast<const FPCGMetadataAttribute<FString>*>(MeshAttributeBase) : nullptr;
			const FPCGMetadataAttribute<FSoftObjectPath>* MeshAttributeSoftObjectPath = bIsSoftObjectPath ? static_cast<const FPCGMetadataAttribute<FSoftObjectPath>*>(MeshAttributeBase) : nullptr;

			const int32 NumPrimitiveDataElements = PrimitiveMetadata->GetItemCountForChild();

			for (int32 TableIndex = 0; TableIndex < NumPrimitiveDataElements; ++TableIndex)
			{
				const PCGMetadataValueKey ValueKey = MeshAttributeString ? MeshAttributeString->GetValueKey(TableIndex) : MeshAttributeSoftObjectPath->GetValueKey(TableIndex);
				const FString MeshPath = MeshAttributeString ? MeshAttributeString->GetValue(TableIndex) : MeshAttributeSoftObjectPath->GetValue(TableIndex).ToString();
				const int32 StringKey = InBinding->GetStringTable().IndexOfByKey(MeshPath);
				UniqueStringKeys.AddUnique(StringKey);
			}

			for (FPCGDataDesc& DataDesc : OutDataDesc->GetDataDescriptionsMutable())
			{
				DataDesc.AddAttribute(FPCGKernelAttributeKey(SMSettings->OutAttributeName, EPCGKernelAttributeType::StringKey), InBinding, &UniqueStringKeys);
			}
		}
		else if (const UScriptStruct* SelectorStruct = SMSettings->MeshSelector.GetScriptStruct())
		{
			UE_LOGF(LogPCG, Error, "Mesh selector not supported by the GPU mesh spawner: %ls", *SelectorStruct->GetName());
		}

		// Allocate bounds if the spawner will write more than one unique value for the mesh bounds.
		if (SMSettings->bApplyMeshBoundsToPoints && UniqueStringKeys.Num() > 1)
		{
			OutDataDesc->AllocatePropertiesForAllData(EPCGPointNativeProperties::BoundsMin | EPCGPointNativeProperties::BoundsMax);
		}
	}

	return OutDataDesc;
}

int UPCGMeshSpawnerKernel::ComputeThreadCount(const UPCGDataBinding* InBinding) const
{
	const TSharedPtr<const FPCGDataCollectionDesc> InputPinDesc = InBinding->GetCachedKernelPinDataDesc(this, PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);
	return ensure(InputPinDesc) ? InputPinDesc->ComputeTotalElementCount() : 0;
}

#if WITH_EDITOR
FString UPCGMeshSpawnerKernel::GetCookedSource(FPCGGPUCompilationContext& InOutContext) const
{
	FString SourceFile;
	ensure(LoadShaderSourceFile(GetSourceFilePath(), EShaderPlatform::SP_PCD3D_SM5, &SourceFile, nullptr));

	const UPCGMeshSpawnerSettingsBase* Settings = CastChecked<UPCGMeshSpawnerSettingsBase>(GetSettings());

	TMap<FString, FStringFormatArg> Defines =
	{
		{ TEXT("ProduceOutputPoints"), GetProduceOutputPoints() ? 1 : 0 },
		{ TEXT("HasCellHashTable"), GetHasCellHashTable() ? 1 : 0 },
		{ TEXT("SelectByStringKey"), Settings->MeshSelector.GetPtr<FPCGMeshSelectorByAttributeStruct>() ? 1 : 0 },
	};

	return FString::Format(*SourceFile, Defines);
}

void UPCGMeshSpawnerKernel::CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalInputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	TObjectPtr<UPCGMeshSpawnerDataInterface> NodeDI = InOutContext.NewObject_AnyThread<UPCGMeshSpawnerDataInterface>(InObjectOuter);
	NodeDI->SetProducerKernel(this);
	OutDataInterfaces.Add(NodeDI);
}

void UPCGMeshSpawnerKernel::CreateAdditionalOutputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalOutputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	UPCGInstanceDataInterface* InstanceDI = InOutContext.NewObject_AnyThread<UPCGInstanceDataInterface>(InObjectOuter);
	InstanceDI->SetProducerKernel(this);
	InstanceDI->SetInputPinProvidingData(PCGPinConstants::DefaultInputLabel);
	InstanceDI->SetCullingCellExtent(GetTargetCullingGridSize());

	const UPCGMeshSpawnerSettingsBase* Settings = CastChecked<UPCGMeshSpawnerSettingsBase>(GetSettings());
	const UScriptStruct* DescriptorStruct = Settings->GetMeshDescriptorWrapperStruct();
	InstanceDI->SetWritesSkinningData(DescriptorStruct && DescriptorStruct->IsChildOf(FPCGSkinnedMeshDescriptorWrapper::StaticStruct()));

	OutDataInterfaces.Add(InstanceDI);
}

bool UPCGMeshSpawnerKernel::UploadInputPinDataToGPU(FName InPinLabel) const
{
	// Primitive table is not actually needed on GPU, is only used statically on CPU for scheduling and primitive setup.
	return InPinLabel != PCGMeshSpawnerKernelConstants::PrimitiveTablePinLabel;
}
#endif

void UPCGMeshSpawnerKernel::AddStaticCreatedStrings(TArray<FString>& InOutStringTable) const
{
	const UPCGMeshSpawnerSettingsBase* SMSettings = CastChecked<UPCGMeshSpawnerSettingsBase>(GetSettings());

	TArray<FSoftObjectPath> MeshPaths;
	if (PCGMeshSpawnerKernel::GatherMeshPaths(SMSettings->MeshSelector, MeshPaths))
	{
		for (const FSoftObjectPath& MeshPath : MeshPaths)
		{
			InOutStringTable.AddUnique(MeshPath.ToString());
		}
	}
}

void UPCGMeshSpawnerKernel::GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const
{
	// Register the attribute this node creates.
	const UPCGMeshSpawnerSettingsBase* SMSettings = CastChecked<UPCGMeshSpawnerSettingsBase>(GetSettings());
	OutKeys.AddUnique(FPCGKernelAttributeKey(SMSettings->OutAttributeName, EPCGKernelAttributeType::StringKey));
}

void UPCGMeshSpawnerKernel::GetInputPins(TArray<FPCGPinProperties>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point);

	// Used to receive analysis data when using by-attribute spawning.
	OutPins.Emplace(PCGMeshSpawnerKernelConstants::InstanceCountsPinLabel, bUseRawInstanceCountsBuffer ? FPCGDataTypeInfoRawBuffer::AsId() : FPCGDataTypeInfoParam::AsId());

	// Used when spawning from primitive table. This data is not actually used by the kernel/on the GPU.
	OutPins.Emplace(PCGMeshSpawnerKernelConstants::PrimitiveTablePinLabel, FPCGDataTypeInfoParam::AsId());

	// Used to receive per-culling-cell min/max position data.
	OutPins.Emplace(PCGMeshSpawnerKernelConstants::CullingCellMinMaxPositionsPinLabel, FPCGDataTypeInfoRawBuffer::AsId());

	if (bHasCellHashTable)
	{
		// Hash table of occupied (value, cell) slots for looking up the instance write slot when cells are hashed.
		OutPins.Emplace(PCGMeshSpawnerKernelConstants::CellHashTablePinLabel, FPCGDataTypeInfoRawBuffer::AsId());
	}
}

void UPCGMeshSpawnerKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	if (GetProduceOutputPoints())
	{
		OutPins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
	}
}

#if WITH_EDITOR
bool UPCGMeshSpawnerKernel::PerformStaticValidation()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMeshSpawnerKernel::PerformStaticValidation);

	if (!Super::PerformStaticValidation())
	{
		return false;
	}

	const UPCGMeshSpawnerSettingsBase* SMSettings = CastChecked<UPCGMeshSpawnerSettingsBase>(GetSettings());

	TArray<FSoftObjectPath> MeshPaths;
	if (PCGMeshSpawnerKernel::GatherMeshPaths(SMSettings->MeshSelector, MeshPaths))
	{
		if (MeshPaths.IsEmpty())
		{
#if PCG_KERNEL_LOGGING_ENABLED
			AddStaticLogEntry(PCGMeshSpawnerKernel::NoMeshEntriesFormat, EPCGKernelLogVerbosity::Error);
#endif
			return false;
		}

		for (const FSoftObjectPath& MeshPath : MeshPaths)
		{
			if (MeshPath.IsNull())
			{
#if PCG_KERNEL_LOGGING_ENABLED
				AddStaticLogEntry(LOCTEXT("UnassignedMesh", "Unassigned mesh."), EPCGKernelLogVerbosity::Error);
#endif
				return false;
			}
		}
	}
	else if (const FPCGMeshSelectorByAttributeStruct* SelectorByAttribute = SMSettings->MeshSelector.GetPtr<FPCGMeshSelectorByAttributeStruct>())
	{
		if (!SelectorByAttribute->MeshAttribute.IsBasicAttribute() || SelectorByAttribute->MeshAttribute.IsReservedAttribute())
		{
#if PCG_KERNEL_LOGGING_ENABLED
			AddStaticLogEntry(LOCTEXT("UnresolvedMeshAttribute", "GPU mesh spawner nodes require the mesh attribute to name an attribute directly."), EPCGKernelLogVerbosity::Error);
#endif
			return false;
		}
	}
	else if (!SMSettings->MeshSelector.GetPtr<FPCGMeshSelectorPrimitiveDataStruct>())
	{
#if PCG_KERNEL_LOGGING_ENABLED
		AddStaticLogEntry(LOCTEXT("InvalidMeshSelector", "Currently GPU mesh spawner nodes must use the Simple, Weighted, By Attribute or Primitive Data mesh selector."), EPCGKernelLogVerbosity::Error);
#endif
		return false;
	}

	// Currently instance packers must be able to specify a full list of attribute names upfront, to build the attribute table at compile time.
	// TODO: We should be able to augment a static attribute table with new attributes at execution time, which will allow other types like regex.
	if (SMSettings->InstancePackerParameters && !SMSettings->InstancePackerParameters->GetAttributeNames(/*OutNames=*/nullptr))
	{
#if PCG_KERNEL_LOGGING_ENABLED
		AddStaticLogEntry(LOCTEXT("InvalidInstancePacker", "Selected instance packer does not support GPU execution."), EPCGKernelLogVerbosity::Error);
#endif
		return false;
	}
	
	return true;
}
#endif

#undef LOCTEXT_NAMESPACE
