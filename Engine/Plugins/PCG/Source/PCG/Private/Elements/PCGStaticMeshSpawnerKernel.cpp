// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGStaticMeshSpawnerKernel.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGModule.h"
#include "Components/PCGProceduralISMComponent.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGPinPropertiesGPU.h"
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
	static const FText CouldNotLoadStaticMeshFormat = LOCTEXT("CouldNotLoadStaticMesh", "Could not load static mesh from path '{0}'.");
	static const FText TooManyPrimitivesFormat = LOCTEXT("TooManyPrimitives", "Attempted to emit too many primitive components, terminated after creating '{0}'.");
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
}

void UPCGStaticMeshSpawnerKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
}

bool UPCGStaticMeshSpawnerKernel::SetupProceduralISMComponents(FPCGContext* InContext, UPCGDataBinding* InBinding) const
{
	AActor* TargetActor = Settings->TargetActor.Get() ? Settings->TargetActor.Get() : InContext->GetTargetActor(nullptr);
	if (!ensure(Settings->MeshSelectorParameters) || !ensure(TargetActor))
	{
		return false;
	}

	FPCGDataCollectionDesc InputDataDesc;
	InBinding->GetKernelPinDataDesc_GameThread(this, PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true, InputDataDesc);

	const uint32 TotalInputPointCount = InputDataDesc.ComputeDataElementCount(EPCGDataType::Point);
	if (TotalInputPointCount == 0)
	{
		return false;
	}

	const FBox LocalBounds = InContext->SourceComponent->GetGridBounds().ShiftBy(-InContext->SourceComponent->GetOwner()->GetActorLocation());

	uint32 CustomFloatCount = 0;

	TArray<FUint32Vector4> AttributeIdOffsetStrides;
	if (Settings->InstanceDataPackerParameters && Settings->InstanceDataPackerParameters->GetAttributeNames(/*OutNames=*/nullptr))
	{
		TArray<FName> AttributeNames;
		Settings->InstanceDataPackerParameters->GetAttributeNames(&AttributeNames);

		for (FName AttributeName : AttributeNames)
		{
			if (AttributeName == NAME_None)
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, /*bQuiet=*/false,
					FText::Format(LOCTEXT("InstanceDataAttributeInvalid", "Invalid instance data attribute specified '{0}'."), FText::FromName(AttributeName)));

				continue;
			}

			if (!InputDataDesc.ContainsAttributeOnAnyData(AttributeName))
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, /*bQuiet=*/false,
					FText::Format(LOCTEXT("InstanceDataAttributeNotFound", "Instance data attribute '{0}' not found."), FText::FromName(AttributeName)));

				continue;
			}
		}

		PCGDataForGPUHelpers::ComputeCustomFloatPacking(InContext, Settings, AttributeNames, InBinding, InputDataDesc, CustomFloatCount, AttributeIdOffsetStrides);
	}

	TArray<float> PrimitiveSelectionCDF;
	int32 SelectorAttributeId = INDEX_NONE;
	TArray<int32> PrimitiveStringKeys;
	TArray<FBox> PrimitiveMeshBounds;
	TArray<FPCGProceduralISMComponentDescriptor> ComponentsToCreate;

	if (const UPCGMeshSelectorByAttribute* SelectorByAttribute = Cast<UPCGMeshSelectorByAttribute>(Settings->MeshSelectorParameters))
	{
		const FName SelectorName = SelectorByAttribute->AttributeName;

		// Compute how many instances we expect for each mesh.
		TMap<int32, uint32> StringKeyToInstanceCount;

		for (const FPCGDataDesc& Desc : InputDataDesc.DataDescs)
		{
			if (Desc.ElementCount <= 0)
			{
				continue;
			}

			for (const FPCGKernelAttributeDesc& AttributeDesc : Desc.AttributeDescs)
			{
				if (AttributeDesc.Name == SelectorName)
				{
					if (AttributeDesc.Type == EPCGKernelAttributeType::StringKey)
					{
						ensure(SelectorAttributeId == INDEX_NONE || SelectorAttributeId == AttributeDesc.Index);
						SelectorAttributeId = AttributeDesc.Index;

						for (int32 AttributeStringKeyValue : AttributeDesc.GetUniqueStringKeys())
						{
							if (AttributeStringKeyValue > 0)
							{
								StringKeyToInstanceCount.FindOrAdd(AttributeStringKeyValue, 0) += Desc.ElementCount;
							}
						}

						// We could early out but we currently continue looping to generate the below warning for mismatched types.
					}
					else
					{
						// Currently only a single type per attribute name is supported (the name/type in the attribute table). It's possible to wire a graph
						// for which an attribute is present with multiple types. Warn if this is encountered.
						PCG_KERNEL_VALIDATION_WARN(InContext, Settings, /*bQuiet=*/false, FText::Format(
							LOCTEXT("MeshSelectorAttributeNotUsable", "Attribute '{0}' not usable for mesh selection, only attributes of type String Key are supported."),
							FText::FromName(SelectorName)));
					}
				}
			}
		}

		if (SelectorAttributeId == INDEX_NONE)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, /*bQuiet=*/false, FText::Format(
				LOCTEXT("MeshSelectorAttributeNotFound", "Mesh selector attribute '{0}' not found."),
				FText::FromName(SelectorName)));

			return false;
		}

		for (const TPair<int32, uint32>& StringKeyAndInstanceCount : StringKeyToInstanceCount)
		{
			if (!ensure(InBinding->GetStringTable().IsValidIndex(StringKeyAndInstanceCount.Key)))
			{
				continue;
			}

			const FString& MeshPathString = InBinding->GetStringTable()[StringKeyAndInstanceCount.Key];
			if (MeshPathString.IsEmpty())
			{
				continue;
			}

			if (ComponentsToCreate.Num() >= PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER)
			{
				PCG_KERNEL_VALIDATION_WARN(InContext, Settings, /*bQuiet=*/false,
					FText::Format(PCGStaticMeshSpawnerKernel::TooManyPrimitivesFormat, FText::FromString(FString::FromInt(PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER))));

				break;
			}

			UStaticMesh* StaticMesh = Cast<UStaticMesh>(FSoftObjectPath(MeshPathString).TryLoad());
			if (!StaticMesh)
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, /*bQuiet=*/false,
					FText::Format(PCGStaticMeshSpawnerKernel::CouldNotLoadStaticMeshFormat, FText::FromString(MeshPathString)));

				continue;
			}

			FPCGProceduralISMComponentDescriptor Descriptor;
			Descriptor = SelectorByAttribute->TemplateDescriptor;
			Descriptor.NumInstances = StringKeyAndInstanceCount.Value;
			Descriptor.LocalBounds = LocalBounds;
			Descriptor.NumCustomFloats = CustomFloatCount;
			Descriptor.StaticMesh = StaticMesh;

			PrimitiveStringKeys.Add(StringKeyAndInstanceCount.Key);
			ComponentsToCreate.Add(MoveTemp(Descriptor));

			if (Settings->bApplyMeshBoundsToPoints)
			{
				PrimitiveMeshBounds.Add(Descriptor.StaticMesh->GetBoundingBox());
			}
		}

		PrimitiveSelectionCDF.SetNumZeroed(ComponentsToCreate.Num());
	}
	else if (const UPCGMeshSelectorWeighted* SelectorWeighted = Cast<UPCGMeshSelectorWeighted>(Settings->MeshSelectorParameters))
	{
		if (SelectorWeighted->MeshEntries.IsEmpty())
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, /*bQuiet=*/false, PCGStaticMeshSpawnerKernel::NoMeshEntriesFormat);

			return false;
		}

		float CumulativeWeight = 0.0f;

		float TotalWeight = 0.0f;
		for (const FPCGMeshSelectorWeightedEntry& Entry : SelectorWeighted->MeshEntries)
		{
			TotalWeight += Entry.Weight;
		}

		if (!ensure(TotalWeight > UE_SMALL_NUMBER))
		{
			return false;
		}

		PrimitiveSelectionCDF.Reserve(SelectorWeighted->MeshEntries.Num());

		for (const FPCGMeshSelectorWeightedEntry& Entry : SelectorWeighted->MeshEntries)
		{
			if (Entry.Descriptor.StaticMesh.IsNull())
			{
				continue;
			}

			if (ComponentsToCreate.Num() >= PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER)
			{
				PCG_KERNEL_VALIDATION_WARN(InContext, Settings, /*bQuiet=*/false,
					FText::Format(PCGStaticMeshSpawnerKernel::TooManyPrimitivesFormat, FText::FromString(FString::FromInt(PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER))));

				break;
			}

			if (UStaticMesh* StaticMesh = Entry.Descriptor.StaticMesh.LoadSynchronous())
			{
				const float Weight = float(Entry.Weight) / TotalWeight;
				CumulativeWeight += Weight;
				PrimitiveSelectionCDF.Add(CumulativeWeight);
				PrimitiveStringKeys.Add(InBinding->GetStringTable().IndexOfByKey(Entry.Descriptor.StaticMesh.ToString()));

				FPCGProceduralISMComponentDescriptor Descriptor;
				Descriptor = Entry.Descriptor;
				Descriptor.LocalBounds = LocalBounds;
				Descriptor.NumCustomFloats = CustomFloatCount;
				Descriptor.StaticMesh = StaticMesh;

				uint32 InstanceCount = FMath::CeilToInt(TotalInputPointCount * Weight);

				if (SelectorWeighted->MeshEntries.Num() > 1)
				{
					// Since we'll be selecting meshes based on random draws using the point random seeds which we don't have on CPU,
					// we may pick more or less than the expected number of instances for each mesh. Use binomial variance to calculate
					// the overallocation that gives 99.7% confidence (3 sigma).
					const double Variance = double(TotalInputPointCount) * Weight * (1.0f - Weight);
					const double Sigma = FMath::Sqrt(Variance);
					const uint32 AdditionalAllocation = FMath::CeilToInt(3.0f * Sigma);

					// Useful for debugging instance counts.
					//UE_LOG(LogPCG, Warning, TEXT("Over allocation, N = %d, P = %.2f, NP = %d, 3sig = %f, Extra = %d (%.2f%%), Calculated = %d, Final = %d"), TotalInputPointCount, Weight, InstanceCount, float(3.0f * Sigma), AdditionalAllocation, float(AdditionalAllocation) / TotalInputPointCount, InstanceCount + AdditionalAllocation, FMath::Min(InstanceCount + AdditionalAllocation, TotalInputPointCount));

					InstanceCount += AdditionalAllocation;
				}

				Descriptor.NumInstances = FMath::Min(InstanceCount, TotalInputPointCount);

				ComponentsToCreate.Add(MoveTemp(Descriptor));

				if (Settings->bApplyMeshBoundsToPoints)
				{
					PrimitiveMeshBounds.Add(Descriptor.StaticMesh->GetBoundingBox());
				}
			}
			else
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, /*bQuiet=*/false,
					FText::Format(PCGStaticMeshSpawnerKernel::CouldNotLoadStaticMeshFormat, FText::FromString(Entry.Descriptor.StaticMesh.ToString())));
			}
		}
	}

	// Validate instance count is not too large.
	{
		uint64 TotalInstanceCount = 0;
		for (const FPCGProceduralISMComponentDescriptor& Desc : ComponentsToCreate)
		{
			TotalInstanceCount += Desc.NumInstances;
		}

		if (TotalInstanceCount >= MAX_INSTANCE_ID)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, /*bQuiet=*/false, FText::Format(
				LOCTEXT("TooManyInstances", "Tried to spawn too many instances ({0}), procedural ISM component creation skipped and instances will not be rendered."),
				FText::FromString(FString::FromInt(TotalInstanceCount))));

			return false;
		}
	}

	FPCGSpawnerPrimitives& Primitives = InBinding->MeshSpawnersToPrimitives.FindOrAdd(this);
	Primitives.NumCustomFloats = CustomFloatCount;
	Primitives.AttributeIdOffsetStrides = MoveTemp(AttributeIdOffsetStrides);
	Primitives.SelectorAttributeId = SelectorAttributeId;
	Primitives.SelectionCDF = MoveTemp(PrimitiveSelectionCDF);
	Primitives.PrimitiveStringKeys = MoveTemp(PrimitiveStringKeys);
	Primitives.PrimitiveMeshBounds = MoveTemp(PrimitiveMeshBounds);

	for (const FPCGProceduralISMComponentDescriptor& Desc : ComponentsToCreate)
	{
		FPCGProceduralISMCBuilderParameters Params;
		Params.Descriptor = Desc;
		Params.bAllowDescriptorChanges = false;

		UPCGManagedProceduralISMComponent* MISMC = PCGManagedProceduralISMComponent::GetOrCreateManagedProceduralISMC(TargetActor, InContext->SourceComponent.Get(), Settings->UID, Params);

		check(MISMC);
		MISMC->SetCrc(InContext->DependenciesCrc);

		// Don't bother registering the resource change as we're transient anyway.
		//InContext->TouchedResources.Emplace(MISMC);

		Primitives.Primitives.Add(MISMC->GetComponent());

		Primitives.NumInstancesAllPrimitives += Desc.NumInstances;
	}

	// Useful for debugging instance counts.
	//UE_LOG(LogPCG, Log, TEXT("Input points %d, total instance count %d (+ %.2f%%)"), TotalInputPointCount, Primitives.NumInstancesAllPrimitives, (float(Primitives.NumInstancesAllPrimitives - TotalInputPointCount) / TotalInputPointCount) * 100.0f);

	return !ComponentsToCreate.IsEmpty();
}

#undef LOCTEXT_NAMESPACE
