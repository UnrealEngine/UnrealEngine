// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGSkinnedMeshSpawnerDataInterface.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGManagedResource.h"
#include "PCGParamData.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/BuiltInKernels/PCGCountUniqueAttributeValuesKernel.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryISKMC.h"
#include "Elements/PCGSkinnedMeshSpawner.h"
#include "Elements/PCGSkinnedMeshSpawnerKernel.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorByAttributeStruct.h"
#include "Helpers/PCGActorHelpers.h"

#include "SceneDefinitions.h"
#include "Engine/AssetManager.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/StreamableManager.h"
#include "Components/InstancedSkinnedMeshComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSkinnedMeshSpawnerDataInterface)

#define LOCTEXT_NAMESPACE "PCGSkinnedMeshSpawnerDataInterface"

namespace PCGSkinnedMeshSpawnerDataInterface
{
	static const FText CouldNotLoadStaticMeshFormat = LOCTEXT("CouldNotLoadSkinnedMesh", "Could not load Skinned mesh from path '{0}'.");
	static const FText TooManyPrimitivesFormat = LOCTEXT("TooManyPrimitives", "Attempted to emit too many primitive components, terminated after creating '{0}'.");
	static const FText NoMeshEntriesFormat = LOCTEXT("NoMeshEntries", "No mesh entries provided in weighted mesh selector.");
}

UComputeDataProvider* UPCGSkinnedMeshSpawnerDataInterface::CreateDataProvider() const
{
	return NewObject<UPCGSkinnedMeshSpawnerDataProvider>();
}

bool UPCGSkinnedMeshSpawnerDataProvider::PerformPreExecuteReadbacks_GameThread(UPCGDataBinding* InBinding)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSkinnedMeshSpawnerDataProvider::PerformPreExecuteReadbacks_GameThread);
	check(InBinding);

	if (!Super::PerformPreExecuteReadbacks_GameThread(InBinding))
	{
		return false;
	}

	const UPCGSkinnedMeshSpawnerSettings* Settings = CastChecked<UPCGSkinnedMeshSpawnerSettings>(GetProducerKernel()->GetSettings());

	// Obtain index of analysis data that we need to read back.
	if (AnalysisDataIndex == INDEX_NONE)
	{
		if (!ensure(Settings->MeshSelector.GetPtr<FPCGMeshSelectorByAttributeStruct>()))
		{
			// Non by-attribute selection does not need to do any readbacks.
			return true;
		}

		AnalysisDataIndex = GetProducerKernel() ? InBinding->GetFirstInputDataIndex(GetProducerKernel(), PCGSkinnedMeshSpawnerConstants::InstanceCountsPinLabel) : INDEX_NONE;

		if (AnalysisDataIndex == INDEX_NONE)
		{
			// No analysis data to read back.
			return true;
		}
	}

	// Readback analysis data - poll until readback complete (return true).
	if (!InBinding->ReadbackInputDataToCPU(AnalysisDataIndex))
	{
		return false;
	}

	const UPCGParamData* AnalysisResultsData = Cast<UPCGParamData>(InBinding->GetInputDataCollection().TaggedData[AnalysisDataIndex].Data);
	const UPCGMetadata* AnalysisMetadata = AnalysisResultsData ? AnalysisResultsData->ConstMetadata() : nullptr;

	const FPCGMetadataAttributeBase* AnalysisValueAttributeBase = AnalysisMetadata ? AnalysisMetadata->GetConstAttribute(PCGAttributeAnalysisKernelConstants::ValueAttributeName) : nullptr;
	const FPCGMetadataAttributeBase* AnalysisCountAttributeBase = AnalysisMetadata ? AnalysisMetadata->GetConstAttribute(PCGAttributeAnalysisKernelConstants::ValueCountAttributeName) : nullptr;

	if (AnalysisValueAttributeBase && AnalysisValueAttributeBase->GetTypeId() == PCG::Private::MetadataTypes<int32>::Id &&
		AnalysisCountAttributeBase && AnalysisCountAttributeBase->GetTypeId() == PCG::Private::MetadataTypes<int32>::Id)
	{
		const FPCGMetadataAttribute<int32>* ValueAttribute = static_cast<const FPCGMetadataAttribute<int32>*>(AnalysisValueAttributeBase);
		const FPCGMetadataAttribute<int32>* CountAttribute = static_cast<const FPCGMetadataAttribute<int32>*>(AnalysisCountAttributeBase);

		const int32 NumElements = AnalysisMetadata->GetItemCountForChild();

		StringKeyToInstanceCount.Reserve(NumElements);

		// TODO: Range based get would scale better.
		for (int64 MetadataKey = 0; MetadataKey < NumElements; ++MetadataKey)
		{
			StringKeyToInstanceCount.Add(ValueAttribute->GetValue(MetadataKey), CountAttribute->GetValue(MetadataKey));
		}
	}
	else
	{
		UE_LOGF(LogPCG, Warning, "No analysis data received by skinned mesh spawner kernel, worst case instance allocations will be made.");

		if (InBinding->GetInputDataCollection().TaggedData[AnalysisDataIndex].Data->IsA<UPCGProxyForGPUData>())
		{
			UE_LOGF(LogPCG, Error, "Data was not read back.");
		}

		return true;
	}

	return true;
}

bool UPCGSkinnedMeshSpawnerDataProvider::PrepareForExecute_GameThread(UPCGDataBinding* InBinding)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSkinnedMeshSpawnerDataProvider::PrepareForExecute_GameThread);
	check(InBinding);
	const UPCGSkinnedMeshSpawnerSettings* Settings = CastChecked<UPCGSkinnedMeshSpawnerSettings>(GetProducerKernel()->GetSettings());

	if (!Super::PrepareForExecute_GameThread(InBinding))
	{
		return false;
	}

	if (!bRegisteredPrimitives)
	{
		InBinding->AddMeshSpawnerPrimitives(GetProducerKernel(), {});
		bRegisteredPrimitives = true;
	}

	TSharedPtr<FPCGContextHandle> ContextHandle = InBinding->GetContextHandle().Pin();
	FPCGContext* Context = ContextHandle ? ContextHandle->GetContext() : nullptr;
	if (!ensure(Context))
	{
		InBinding->AddCompletedMeshSpawnerKernel(GetProducerKernel());
		return true;
	}

	UPCGComponent* SourceComponent = Cast<UPCGComponent>(Context->ExecutionSource.Get());
	if (!ensure(SourceComponent))
	{
		InBinding->AddCompletedMeshSpawnerKernel(GetProducerKernel());
		return true;
	}

	const FPCGMeshSelectorByAttributeStruct* Selector = Settings->MeshSelector.GetPtr<FPCGMeshSelectorByAttributeStruct>();

	if (SelectorAttributeId == INDEX_NONE && ensure(Selector))
	{
		ResolveSelectorAttributeId(Context, InBinding, Selector->MeshAttribute.GetName(), /*bAllowIntegerSelector=*/false);

		if (SelectorAttributeId == INDEX_NONE)
		{
			InBinding->AddCompletedMeshSpawnerKernel(GetProducerKernel());
			return true;
		}

		if (Context->AsyncState.ShouldStop())
		{
			return false;
		}
	}

	if (!bPrimitiveDescriptorsCreated)
	{
		CreatePrimitiveDescriptors(Context, InBinding);

		TArray<FSoftObjectPath> PathsToLoad;
		PathsToLoad.Reserve(PrimitiveDescriptors.Num());

		for (const FPCGSoftSkinnedMeshComponentDescriptor& PrimitiveDescriptor : PrimitiveDescriptors)
		{
			if (!PrimitiveDescriptor.SkinnedAsset.IsNull())
			{
				UE_LOGF(LogPCG, Verbose, "Request '%ls' to load.", *PrimitiveDescriptor.SkinnedAsset.ToString());
				PathsToLoad.Add(PrimitiveDescriptor.SkinnedAsset.ToSoftObjectPath());
			}
		}

		if (!PathsToLoad.IsEmpty())
		{
			ensure(!LoadHandle);
			LoadHandle = UAssetManager::Get().GetStreamableManager().RequestAsyncLoad(MoveTemp(PathsToLoad));
		}

		bPrimitiveDescriptorsCreated = true;

		if (Context->AsyncState.ShouldStop())
		{
			return false;
		}
	}

	if (!bMeshAssetsLoaded)
	{
		for (const FPCGSoftSkinnedMeshComponentDescriptor& PrimitiveDescriptor : PrimitiveDescriptors)
		{
			if (PrimitiveDescriptor.SkinnedAsset.IsPending())
			{
				UE_LOGF(LogPCG, Verbose, "Waiting for '%ls' to load.", *PrimitiveDescriptor.SkinnedAsset.ToString());

				return false;
			}
		}

		bool bAnyInvalid = false;

		// User could pass us any soft object path so verify skinned assets were loaded.
		for (const FPCGSoftSkinnedMeshComponentDescriptor& PrimitiveDescriptor : PrimitiveDescriptors)
		{
			if (!Cast<USkinnedAsset>(PrimitiveDescriptor.SkinnedAsset.Get()))
			{
				UE_LOGF(LogPCG, Error, "Tried to use asset '%ls' as a skinned asset.", *PrimitiveDescriptor.SkinnedAsset.ToString());
				bAnyInvalid = true;
			}
		}

		if (bAnyInvalid)
		{
			PrimitiveDescriptors.Reset();
		}

		bMeshAssetsLoaded = true;
	}

	if (!bPrimitivesSetUp)
	{
		if (!SetupPrimitives(Context, InBinding))
		{
			return false;
		}

		bPrimitivesSetUp = true;

		if (NumPrimitivesSetup > 0)
		{
			SourceComponent->NotifyProceduralInstancesInUse();
		}
		else
		{
			// No component set up means we have no more work to do.
			InBinding->AddCompletedMeshSpawnerKernel(GetProducerKernel());
			return true;
		}

		if (Context->AsyncState.ShouldStop())
		{
			return false;
		}
	}

	InBinding->AddCompletedMeshSpawnerKernel(GetProducerKernel());
	return true;
}

void UPCGSkinnedMeshSpawnerDataProvider::Reset()
{
	Super::Reset();

	StringKeyToInstanceCount.Empty();
	PrimitiveDescriptors.Empty();
}

void UPCGSkinnedMeshSpawnerDataProvider::CreatePrimitiveDescriptors(FPCGContext* InContext, UPCGDataBinding* InBinding)
{
	PrimitiveDescriptors.Empty();

	const UPCGSkinnedMeshSpawnerSettings* Settings = CastChecked<UPCGSkinnedMeshSpawnerSettings>(GetProducerKernel()->GetSettings());

	AActor* TargetActor = Settings->TargetActor.Get() ? Settings->TargetActor.Get() : InContext->GetTypedExecutionTarget<AActor>();
	const FPCGMeshSelectorByAttributeStruct* Selector = Settings->MeshSelector.GetPtr<FPCGMeshSelectorByAttributeStruct>();

	if (!ensure(Selector) || !ensure(TargetActor))
	{
		return;
	}

	const TSharedPtr<const FPCGDataCollectionDesc> InputDataDesc = InBinding->GetCachedKernelPinDataDesc(GetProducerKernel(), PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);

	if (!ensure(InputDataDesc))
	{
		return;
	}

	const int32 TotalInputPointCount = InputDataDesc->ComputeTotalElementCount();
	if (TotalInputPointCount == 0)
	{
		return;
	}

	if (TotalInputPointCount >= MAX_INSTANCE_ID)
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, Settings, FText::Format(LOCTEXT("TooManyInstances", "Tried to spawn too many instances ({0}), procedural ISM component creation skipped and instances will not be rendered."), TotalInputPointCount));
		return;
	}

	UPCGComponent* SourceComponent = Cast<UPCGComponent>(InContext->ExecutionSource.Get());
	if (!SourceComponent)
	{
		return;
	}

	const TOptional<TConstArrayView<FPCGAttributePropertyInputSelector>> AttributeSelectors = Settings->InstancePackerParameters ? Settings->InstancePackerParameters->GetAttributeSelectors() : TOptional<TConstArrayView<FPCGAttributePropertyInputSelector>>();

	if (AttributeSelectors.IsSet())
	{
		ValidateAndComputeCustomFloatPacking(InContext, InputDataDesc, AttributeSelectors.GetValue());
	}

	if (Selector)
	{
		const FName SelectorName = Selector->MeshAttribute.GetName();

		// Compute how many instances we expect for each mesh, if we do not already have the answer from analysis.
		if (StringKeyToInstanceCount.IsEmpty())
		{
			for (const FPCGDataDesc& Desc : InputDataDesc->GetDataDescriptions())
			{
				if (Desc.GetElementCount().X <= 0)
				{
					continue;
				}

				for (const FPCGKernelAttributeDesc& AttributeDesc : Desc.GetAttributeDescriptions())
				{
					if (AttributeDesc.GetAttributeKey().GetIdentifier().Name == SelectorName)
					{
						if (AttributeDesc.GetAttributeKey().GetType() == EPCGKernelAttributeType::StringKey)
						{
							for (int32 AttributeStringKeyValue : AttributeDesc.GetUniqueStringKeys())
							{
								if (AttributeStringKeyValue > 0)
								{
									StringKeyToInstanceCount.FindOrAdd(AttributeStringKeyValue, 0) += Desc.GetElementCount().X;
								}
							}

							// We could early out but we currently continue looping to generate the below warning for mismatched types.
						}
						else
						{
							// Currently only a single type per attribute name is supported (the name/type in the attribute table). It's possible to wire a graph
							// for which an attribute is present with multiple types. Warn if this is encountered.
							PCG_KERNEL_VALIDATION_WARN(InContext, Settings, FText::Format(
								LOCTEXT("MeshSelectorAttributeNotUsable", "Attribute '{0}' not usable for mesh selection, only attributes of type String Key are supported."),
								FText::FromName(SelectorName)));
						}
					}
				}
			}
		}

		PrimitiveDescriptors.Reserve(StringKeyToInstanceCount.Num());

		for (const TPair<int32, uint32>& StringKeyAndInstanceCount : StringKeyToInstanceCount)
		{
			if (StringKeyAndInstanceCount.Value == 0)
			{
				continue;
			}

			if (!ensure(InBinding->GetStringTable().IsValidIndex(StringKeyAndInstanceCount.Key)))
			{
				continue;
			}

			const FString& MeshPathString = InBinding->GetStringTable()[StringKeyAndInstanceCount.Key];
			if (MeshPathString.IsEmpty())
			{
				continue;
			}

			if (PrimitiveDescriptors.Num() >= PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER)
			{
				PCG_KERNEL_VALIDATION_WARN(InContext, Settings,
					FText::Format(PCGSkinnedMeshSpawnerDataInterface::TooManyPrimitivesFormat, FText::FromString(FString::FromInt(PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER))));

				break;
			}

			FPCGSoftSkinnedMeshComponentDescriptor Descriptor{};

			if (const FPCGSkinnedMeshDescriptorWrapper* TemplateWrapper = Selector->TemplateDescriptor.GetPtr<FPCGSkinnedMeshDescriptorWrapper>())
			{
				Descriptor = TemplateWrapper->Descriptor;
			}

			Descriptor.bIsInstanceDataGPUOnly = true;
			Descriptor.PrimitiveBoundsOverride = SourceComponent->GetGridBounds();
			Descriptor.NumInstancesGPUOnly = StringKeyAndInstanceCount.Value;
			Descriptor.NumCustomDataFloatsGPUOnly = CustomFloatCount;
			Descriptor.SkinnedAsset = FSoftObjectPath(MeshPathString);
			Descriptor.bAffectDynamicIndirectLighting = false; // Not supported
			Descriptor.bAffectDistanceFieldLighting = false; // Not supported

			// Sanity check instance count.
			if (!ensure(Descriptor.NumInstancesGPUOnly <= TotalInputPointCount))
			{
				Descriptor.NumInstancesGPUOnly = TotalInputPointCount;
			}

			// For by-attribute spawning, the primitive ID is the mesh path string key.
			PrimitiveIds.Add(StringKeyAndInstanceCount.Key);
			PrimitiveStringKeys.Add(StringKeyAndInstanceCount.Key);
			PrimitiveDescriptors.Add(MoveTemp(Descriptor));
		}

		PrimitiveSelectionCDF.SetNumZeroed(PrimitiveDescriptors.Num());
	}

	FPCGSpawnerPrimitives& Primitives = InBinding->FindOrAddMeshSpawnerPrimitives(GetProducerKernel());
	Primitives.NumCustomFloats = CustomFloatCount;
	Primitives.AttributeIdOffsetStrides = AttributeIdOffsetStrides;
	Primitives.SelectorAttributeId = SelectorAttributeId;
	Primitives.SelectionCDF = PrimitiveSelectionCDF;
	Primitives.PrimitiveMeshBounds = PrimitiveMeshBounds;

	// Useful for debugging instance counts.
	//UE_LOGF(LogPCG, Log, "Input points %d, total instance count %d (+ %.2f%%)", TotalInputPointCount, Primitives.NumInstancesAllPrimitives, (float(Primitives.NumInstancesAllPrimitives - TotalInputPointCount) / TotalInputPointCount) * 100.0f);
}

bool UPCGSkinnedMeshSpawnerDataProvider::SetupPrimitives(FPCGContext* InContext, UPCGDataBinding* InBinding)
{
	if (PrimitiveDescriptors.IsEmpty())
	{
		return true;
	}

	const UPCGSkinnedMeshSpawnerSettings* Settings = CastChecked<UPCGSkinnedMeshSpawnerSettings>(GetProducerKernel()->GetSettings());

	AActor* TargetActor = Settings->TargetActor.Get() ? Settings->TargetActor.Get() : InContext->GetTypedExecutionTarget<AActor>();
	if (!ensure(TargetActor))
	{
		return true;
	}

	FPCGSpawnerPrimitives* Primitives = InBinding->FindMeshSpawnerPrimitives(GetProducerKernel());
	if (!Primitives)
	{
		return true;
	}

	TSharedPtr<FPCGPrimitiveFactoryISKMC> Factory;

	if (!Primitives->PrimitiveFactory)
	{
		Factory = MakeShared<FPCGPrimitiveFactoryISKMC>();

		Primitives->PrimitiveFactory = Factory;

		FPCGPrimitiveFactoryISKMC::FParameters Params;
		Params.Descriptors = PrimitiveDescriptors;
		Params.TargetActor = TargetActor;

		Factory->Initialize(MoveTemp(Params));
	}
	else
	{
		Factory = StaticCastSharedPtr<FPCGPrimitiveFactoryISKMC>(Primitives->PrimitiveFactory);
	}

	if (!Factory->Create(InContext))
	{
		// Not finished, continue next tick.
		return false;
	}

	if (Settings->bApplyMeshBoundsToPoints)
	{
		for (int32 PrimitiveIndex = 0; PrimitiveIndex < Factory->GetNumPrimitives(); ++PrimitiveIndex)
		{
			PrimitiveMeshBounds.Add(Factory->GetMeshBounds(PrimitiveIndex));
		}
	}

	NumPrimitivesSetup = Factory->GetNumPrimitives();

	return true;
}

#undef LOCTEXT_NAMESPACE
