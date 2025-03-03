// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGStaticMeshSpawnerKernel.h"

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
#include "Compute/DataInterfaces/PCGInstanceDataInterface.h"
#include "Compute/DataInterfaces/Elements/PCGStaticMeshSpawnerDataInterface.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "Graph/PCGGPUGraphCompilationContext.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshSelectorByAttribute.h"
#include "MeshSelectors/PCGMeshSelectorWeighted.h"

#include "ShaderCompilerCore.h"
#include "Engine/StaticMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGStaticMeshSpawnerKernel)

#define LOCTEXT_NAMESPACE "PCGStaticMeshSpawnerKernel"

namespace PCGStaticMeshSpawnerKernel
{
	static const FText NoMeshEntriesFormat = LOCTEXT("NoMeshEntries", "No mesh entries provided in weighted mesh selector.");
}

void UPCGStaticMeshSpawnerKernel::Initialize(const UPCGStaticMeshSpawnerSettings* InSettings, bool bLogDescriptions)
{
	Super::Initialize(bLogDescriptions);

	Settings = InSettings;
}

const UPCGSettings* UPCGStaticMeshSpawnerKernel::GetSettings() const
{
	return Settings;
}

bool UPCGStaticMeshSpawnerKernel::IsKernelValid(FPCGContext* InContext, bool bQuiet) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGStaticMeshSpawnerKernel::IsKernelValid);

	if (!Super::IsKernelValid(InContext, bQuiet) || !ensure(Settings))
	{
		return false;
	}

	if (!ValidatePCGNode(InContext, bQuiet, Cast<UPCGSettings>(Settings)))
	{
		return false;
	}

	if (UPCGMeshSelectorWeighted* SelectorWeighted = Cast<UPCGMeshSelectorWeighted>(Settings->MeshSelectorParameters))
	{
		if (SelectorWeighted->MeshEntries.IsEmpty())
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, PCGStaticMeshSpawnerKernel::NoMeshEntriesFormat);
			return false;
		}

		for (const FPCGMeshSelectorWeightedEntry& Entry : SelectorWeighted->MeshEntries)
		{
			if (Entry.Descriptor.StaticMesh.IsNull())
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, LOCTEXT("UnassignedMesh", "Unassigned mesh."));
				return false;
			}
		}
	}
	else if (!Settings->MeshSelectorParameters || !Settings->MeshSelectorParameters->IsA<UPCGMeshSelectorByAttribute>())
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, LOCTEXT("InvalidMeshSelector", "Currently GPU Static Mesh Spawner nodes must use PCGMeshSelectorWeighted or UPCGMeshSelectorByAttribute as the mesh selector type."));
		return false;
	}

	// Currently instance packers must be able to specify a full list of attribute names upfront, to build the attribute table at compile time.
	// TODO: We should be able to augment a static attribute table with new attributes at execution time, which will allow other types like regex.
	if (Settings->InstanceDataPackerParameters && !Settings->InstanceDataPackerParameters->GetAttributeNames(/*OutNames=*/nullptr))
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, LOCTEXT("InvalidInstancePacker", "Selected instance packer does not support GPU execution."));
		return false;
	}

	return true;
}

bool UPCGStaticMeshSpawnerKernel::ComputeOutputBindingDataDesc(const UPCGComputeGraph* InGraph, FName InOutputPinLabel, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const
{
	check(InGraph);
	check(InBinding);

	// Code assumes single output pin.
	if (!ensure(InOutputPinLabel == PCGPinConstants::DefaultOutputLabel))
	{
		return false;
	}

	// Forward data from In to Out.
	FPCGDataCollectionDesc PinDesc;
	ensure(InBinding->GetKernelPinDataDesc_GameThread(this, PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true, PinDesc));

	// Add output attribute (selected mesh).
	{
		// Create unique value keys for the output string.
		if (UPCGMeshSelectorWeighted* SelectorWeighted = Cast<UPCGMeshSelectorWeighted>(Settings->MeshSelectorParameters))
		{
			TArray<int32> UniqueStringKeys;

			// Weighted selection - add explicit strings from settings.
			for (const FPCGMeshSelectorWeightedEntry& Entry : SelectorWeighted->MeshEntries)
			{
				const FString Value = Entry.Descriptor.StaticMesh.ToString();
				const int32 StringIndex = InBinding->GetStringTable().IndexOfByKey(Value);
				if (ensureAlways(StringIndex != INDEX_NONE))
				{
					UniqueStringKeys.AddUnique(StringIndex);
				}
			}

			PinDesc.AddAttributeToAllData(FPCGKernelAttributeKey(Settings->OutAttributeName, EPCGKernelAttributeType::StringKey), InBinding, &UniqueStringKeys);
		}
		else if (UPCGMeshSelectorByAttribute* SelectorByAttribute = Cast<UPCGMeshSelectorByAttribute>(Settings->MeshSelectorParameters))
		{
			// By-attribute selection - pass on strings from input attribute.
			if (SelectorByAttribute->AttributeName != NAME_None)
			{
				TArray<int32> StringKeys;

				for (FPCGDataDesc& DataDesc : PinDesc.DataDescs)
				{
					StringKeys.Empty();

					for (const FPCGKernelAttributeDesc& AttrDesc : DataDesc.AttributeDescs)
					{
						if (AttrDesc.Name == SelectorByAttribute->AttributeName)
						{
							StringKeys = AttrDesc.GetUniqueStringKeys();
							break;
						}
					}

					DataDesc.AddAttribute(FPCGKernelAttributeKey(Settings->OutAttributeName, EPCGKernelAttributeType::StringKey), InBinding, &StringKeys);
				}
			}
		}
		else if (Settings->MeshSelectorParameters)
		{
			UE_LOG(LogPCG, Error, TEXT("Mesh selector not supported by GPU Static Mesh Spawner: %s"), *Settings->MeshSelectorParameters->GetName());
		}
	}

	OutDataDesc = MoveTemp(PinDesc);
	return true;
}

int UPCGStaticMeshSpawnerKernel::ComputeThreadCount(const UPCGDataBinding* InBinding) const
{
	FPCGDataCollectionDesc InputPinDesc;
	ensure(InBinding->GetKernelPinDataDesc_GameThread(this, PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true, InputPinDesc));

	return InputPinDesc.ComputeDataElementCount(EPCGDataType::Point);
}

#if WITH_EDITOR
FString UPCGStaticMeshSpawnerKernel::GetCookedSource(const UPCGComputeGraph* InComputeGraph) const
{
	FString TemplateFile;
	ensure(LoadShaderSourceFile(TEXT("/Plugin/PCG/Private/Elements/PCGStaticMeshSpawner.usf"), EShaderPlatform::SP_PCD3D_SM5, &TemplateFile, nullptr));
	return TemplateFile;
}

void UPCGStaticMeshSpawnerKernel::CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalInputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	TObjectPtr<UPCGStaticMeshSpawnerDataInterface> NodeDI = InOutContext.NewObject_AnyThread<UPCGStaticMeshSpawnerDataInterface>(InObjectOuter);
	NodeDI->ProducerKernel = this;
	OutDataInterfaces.Add(NodeDI);
}

void UPCGStaticMeshSpawnerKernel::CreateAdditionalOutputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalOutputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	UPCGInstanceDataInterface* InstanceDI = InOutContext.NewObject_AnyThread<UPCGInstanceDataInterface>(InObjectOuter);
	InstanceDI->ProducerKernel = this;
	InstanceDI->InputPinProvidingData = PCGPinConstants::DefaultInputLabel;
	OutDataInterfaces.Add(InstanceDI);
}
#endif

void UPCGStaticMeshSpawnerKernel::AddStaticCreatedStrings(TArray<FString>& InOutStringTable) const
{
	if (UPCGMeshSelectorWeighted* SelectorWeighted = Cast<UPCGMeshSelectorWeighted>(Settings->MeshSelectorParameters))
	{
		for (const FPCGMeshSelectorWeightedEntry& Entry : SelectorWeighted->MeshEntries)
		{
			InOutStringTable.AddUnique(Entry.Descriptor.StaticMesh.ToString());
		}
	}
}

void UPCGStaticMeshSpawnerKernel::GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const
{
	// Register the attribute this node creates.
	OutKeys.AddUnique(FPCGKernelAttributeKey(Settings->OutAttributeName, EPCGKernelAttributeType::StringKey));
}

void UPCGStaticMeshSpawnerKernel::GetInputPins(TArray<FPCGPinProperties>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point);
	OutPins.Emplace(PCGStaticMeshSpawnerConstants::InstanceCountsPinLabel, EPCGDataType::Param);
}

void UPCGStaticMeshSpawnerKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
}

#undef LOCTEXT_NAMESPACE
