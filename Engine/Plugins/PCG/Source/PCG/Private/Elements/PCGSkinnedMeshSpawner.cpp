// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGSkinnedMeshSpawner.h"

#include "PCGCustomVersion.h"
#include "PCGManagedResource.h"
#include "PCGManagedResourceContainer.h"
#include "Compute/PCGKernelHelpers.h"
#include "Compute/BuiltInKernels/PCGCountUniqueAttributeValuesKernel.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGSpatialData.h"
#include "Elements/PCGSkinnedMeshSpawnerContext.h"
#include "Elements/PCGSkinnedMeshSpawnerKernel.h"
#include "Graph/PCGGPUGraphCompilationContext.h"
#include "Helpers/PCGActorHelpers.h"
#include "Helpers/PCGHelpers.h"
#include "InstanceDataPackers/PCGInstanceDataPackerByAttribute.h"
#include "InstanceDataPackers/PCGInstanceDataPackerByRegex.h"
#include "InstanceDataPackers/PCGSkinnedMeshInstanceDataPackerByAttribute.h"
#include "InstanceDataPackers/PCGSkinnedMeshInstanceDataPackerByRegex.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "MeshSelectors/PCGMeshSelectorByAttributeStruct.h"
#include "MeshSelectors/PCGSkinnedMeshSelector.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"

#include "Animation/TransformProviderData.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Materials/MaterialInterface.h"
#include "UObject/Package.h"

#if WITH_EDITOR
#include "ScopedTransaction.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSkinnedMeshSpawner)

#define LOCTEXT_NAMESPACE "PCGSkinnedMeshSpawnerElement"

UPCGSkinnedMeshSpawnerSettings::UPCGSkinnedMeshSpawnerSettings(const FObjectInitializer &ObjectInitializer)
{
	if (!this->HasAnyFlags(RF_ClassDefaultObject))
	{
		SetMeshSelector<FPCGMeshSelectorByAttributeStruct>();
	}
}

#if WITH_EDITOR
void UPCGSkinnedMeshSpawnerSettings::CreateKernels(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, const UPCGNode* InNode, TArray<UPCGComputeKernel*>& OutKernels, TArray<FPCGKernelEdge>& OutEdges) const
{
	PCGKernelHelpers::FCreateKernelParams CreateParams(InObjectOuter, this, InNode);

	const bool bProduceOutputPoints = !InNode || InNode->IsOutputPinConnected(PCGPinConstants::DefaultOutputLabel) || bIsInspecting || bDebug;

	if (!bProduceOutputPoints)
	{
		CreateParams.NodeOutputPinsToWire.Empty();
	}

	UPCGSkinnedMeshSpawnerKernel* SpawnerKernel = PCGKernelHelpers::CreateKernel<UPCGSkinnedMeshSpawnerKernel>(InOutContext, CreateParams, OutKernels, OutEdges);
	SpawnerKernel->SetProduceOutputPoints(bProduceOutputPoints);

	// If doing by-attribute selection, add analysis kernel that will count how many instances of each mesh are present.
	if (const FPCGMeshSelectorByAttributeStruct* Selector = MeshSelector.GetPtr<FPCGMeshSelectorByAttributeStruct>())
	{
		// Don't wire count kernel to node output pin, wire manually to the spawner kernel below.
		CreateParams.NodeOutputPinsToWire.Empty();

		UPCGCountUniqueAttributeValuesKernel* CountKernel = PCGKernelHelpers::CreateKernel<UPCGCountUniqueAttributeValuesKernel>(InOutContext, CreateParams, OutKernels, OutEdges);
		CountKernel->SetAttributeName(Selector->MeshAttribute.GetName());
		// We operate across all input data rather than spawning for each input data separately.
		CountKernel->SetEmitPerDataCounts(false);
		CountKernel->SetMaxNumUniqueValuesSource(EPCGMaxNumUniqueValuesSource::StringKeyValues);

		OutEdges.Emplace(FPCGPinReference(CountKernel, PCGPinConstants::DefaultOutputLabel), FPCGPinReference(SpawnerKernel, PCGSkinnedMeshSpawnerConstants::InstanceCountsPinLabel));
	}
}

FText UPCGSkinnedMeshSpawnerSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Instanced Skinned Mesh Spawner");
}

void UPCGSkinnedMeshSpawnerSettings::ApplyDeprecation(UPCGNode* InOutNode)
{
	check(InOutNode);
	Super::ApplyDeprecation(InOutNode);
}

EPCGChangeType UPCGSkinnedMeshSpawnerSettings::GetChangeTypeForProperty(FPropertyChangedEvent& InPropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyChangedEvent);

	// Mesh selectors can drive node pins.
	if (InPropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, MeshSelector))
	{
		ChangeType |= EPCGChangeType::Structural | EPCGChangeType::Cosmetic;
	}

	return ChangeType;
}
#endif

TArray<FPCGPinProperties> UPCGSkinnedMeshSpawnerSettings::InputPinProperties() const
{
	// Note: If executing on the GPU, we need to prevent multiple connections on inputs, since it is not supported at this time.
	// Also note: Since the ShouldExecuteOnGPU() is already tied to structural changes, we don't need to implement any logic for this in GetChangeTypeForProperty()
	const bool bAllowMultipleConnections = !ShouldExecuteOnGPU();

	TArray<FPCGPinProperties> Properties;
	FPCGPinProperties& InputPinProperty = Properties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point, bAllowMultipleConnections);
	InputPinProperty.SetRequiredPin();

	if (const FPCGMeshSelectorStructBase* Selector = GetMeshSelector())
	{
		Selector->AddInputPins(Properties);
	}

	return Properties;
}

FPCGElementPtr UPCGSkinnedMeshSpawnerSettings::CreateElement() const
{
	return MakeShared<FPCGSkinnedMeshSpawnerElement>();
}

FPCGContext* FPCGSkinnedMeshSpawnerElement::CreateContext()
{
	return new FPCGSkinnedMeshSpawnerContext();
}

bool FPCGSkinnedMeshSpawnerElement::PrepareDataInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSkinnedMeshSpawnerElement::PrepareDataInternal);
	// TODO : time-sliced implementation
	FPCGSkinnedMeshSpawnerContext* Context = static_cast<FPCGSkinnedMeshSpawnerContext*>(InContext);
	const UPCGSkinnedMeshSpawnerSettings* Settings = Context->GetInputSettings<UPCGSkinnedMeshSpawnerSettings>();
	check(Settings);

	if (!Settings->GetMeshSelector())
	{
		PCGE_LOG(Error, GraphAndLog, LOCTEXT("InvalidMeshSelectorInstance", "No mesh selector is set on the Skinned Mesh Spawner"));
		return true;
	}

	IPCGGraphExecutionSource* ExecutionSource = Context->ExecutionSource.Get();
	FPCGManagedResourceContainerHelper ManagedResourcesContainerHelper(ExecutionSource);

#if WITH_EDITOR
	// In editor, we always want to generate this data for inspection & to prevent caching issues
	const bool bGenerateOutput = true;
#else
	const bool bGenerateOutput = Context->Node && Context->Node->IsOutputPinConnected(PCGPinConstants::DefaultOutputLabel);
#endif

	// Check if we can reuse existing resources
	bool& bSkippedDueToReuse = Context->bSkippedDueToReuse;

	if (!Context->bReuseCheckDone)
	{
		// Compute CRC if it has not been computed (it likely isn't, but this is to futureproof this)
		if (!Context->DependenciesCrc.IsValid())
		{
			FPCGDataCollection TempCollection;
			const FPCGDataCollection* InputDataCollectionPtr = &Context->InputData;

			// If the collection didn't have any Data crc information yet, we need to compute it, but can't do it on the input directly.
			if (Context->InputData.DataCrcs.Num() != Context->InputData.TaggedData.Num())
			{
				TempCollection = Context->InputData;
				TempCollection.ComputeCrcs(ShouldComputeFullOutputDataCrc(Context));
				InputDataCollectionPtr = &TempCollection;
			}

			GetDependenciesCrc(FPCGGetDependenciesCrcParams(InputDataCollectionPtr, Settings, Context->ExecutionSource.Get()), Context->DependenciesCrc);
		}
		
		if (Context->DependenciesCrc.IsValid() && ManagedResourcesContainerHelper.IsValid())
		{
			int32 CrcReuseCount = 0;
			TArray<UPCGManagedISKMComponent*> MISKMCs;
			ManagedResourcesContainerHelper.ForEachManagedResource([&MISKMCs, &Context, Settings, &CrcReuseCount](UPCGManagedResource* InResource)
			{
				if (UPCGManagedISKMComponent* Resource = Cast<UPCGManagedISKMComponent>(InResource))
				{
					if (Resource->GetCrc().IsValid() && Resource->GetCrc() == Context->DependenciesCrc && Resource->GetCrcReuseCount() != INDEX_NONE)
					{
						if (ensure(CrcReuseCount == 0 || CrcReuseCount == Resource->GetCrcReuseCount()))
						{
							CrcReuseCount = Resource->GetCrcReuseCount();
							MISKMCs.Add(Resource);
						}
					}
				}
			});

			if (CrcReuseCount > 0 && CrcReuseCount == MISKMCs.Num())
			{
				for (UPCGManagedISKMComponent* MISKMC : MISKMCs)
				{
					if (!MISKMC->IsMarkedUnused() && Settings->bWarnOnIdenticalSpawn)
					{
						// TODO: Revisit if the stack is added to the managed components at creation
						PCGLog::LogWarningOnGraph(LOCTEXT("IdenticalABMCSpawn", "Identical Instanced Skinned Mesh Component spawn occurred. It may be beneficial to re-check graph logic for identical spawn conditions (same mesh descriptor at same location, etc) or repeated nodes."), Context);
					}

					MISKMC->MarkAsReused();
					Context->UsedResources.Resources.Add(MISKMC);
				}

				bSkippedDueToReuse = true;
			}
		}

		Context->bReuseCheckDone = true;
	}

	// Early out - if we've established we could reuse resources and there is no need to generate an output, quit now
	if (!bGenerateOutput && bSkippedDueToReuse)
	{
		return true;
	}

	// perform mesh selection
	TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;

	while(Context->CurrentInputIndex < Inputs.Num())
	{
		if (!Context->bCurrentInputSetup)
		{
			const FPCGTaggedData& Input = Inputs[Context->CurrentInputIndex];
			const UPCGSpatialData* SpatialData = Cast<UPCGSpatialData>(Input.Data);

			if (!SpatialData)
			{
				PCGE_LOG(Error, GraphAndLog, LOCTEXT("InvalidInputData", "Invalid input data"));
				++Context->CurrentInputIndex;
				continue;
			}

			const UPCGBasePointData* PointData = SpatialData->ToBasePointData(Context);
			if (!PointData)
			{
				PCGE_LOG(Error, GraphAndLog, LOCTEXT("NoPointDataInInput", "Unable to get point data from input"));
				++Context->CurrentInputIndex;
				continue;
			}

			AActor* TargetActor = Settings->TargetActor.Get() ? Settings->TargetActor.Get() : Context->GetTypedExecutionTarget<AActor>();
			if (!TargetActor)
			{
				PCGE_LOG(Error, GraphAndLog, LOCTEXT("InvalidTargetActor", "Invalid target actor. Ensure TargetActor member is initialized when creating SpatialData."));
				++Context->CurrentInputIndex;
				continue;
			}

			if (bGenerateOutput)
			{
				FPCGTaggedData& Output = Outputs.Add_GetRef(Input);

				UPCGBasePointData* OutputPointData = FPCGContext::NewPointData_AnyThread(Context);

				FPCGInitializeFromDataParams InitializeFromDataParams(PointData);
				InitializeFromDataParams.bInheritSpatialData = false;
				OutputPointData->InitializeFromDataWithParams(InitializeFromDataParams);

				OutputPointData->SetNumPoints(PointData->GetNumPoints());
				OutputPointData->AllocateProperties(PointData->GetAllocatedProperties());

				if (OutputPointData->Metadata->HasAttribute(Settings->OutAttributeName))
				{
					OutputPointData->Metadata->DeleteAttribute(Settings->OutAttributeName);
					PCGE_LOG(Verbose, LogOnly, FText::Format(LOCTEXT("AttributeOverwritten", "Metadata attribute '{0}' is being overwritten in the output data"), FText::FromName(Settings->OutAttributeName)));
				}

				OutputPointData->Metadata->CreateStringAttribute(Settings->OutAttributeName, FName(NAME_None).ToString(), /*bAllowsInterpolation=*/false);

				Output.Data = OutputPointData;
				check(!Context->CurrentOutputPointData);
				Context->CurrentOutputPointData = OutputPointData;
			}

			FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData = Context->MeshInstancesData.Emplace_GetRef();
			InstanceListData.TargetActor = TargetActor;
			InstanceListData.SpatialData = PointData;

			Context->CurrentPointData = PointData;
			Context->bCurrentInputSetup = true;
		}

		// TODO: If we know we re-use the mesh components, we should not run the Selection, as it can be pretty costly.
		// At the moment, the selection is filling the output point data, so it is necessary to run it. But we should just hit the cache in that case.
		if (!Context->bSelectionDone)
		{
			check(Context->CurrentPointData);
			FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData = Context->MeshInstancesData.Last();
			const FPCGMeshSelectorStructBase* Selector = Settings->GetMeshSelector();
			check(Selector);
			Context->bSelectionDone = Selector->SelectMeshInstances(*Context, Settings, Context->CurrentPointData, InstanceListData.MeshInstances, Context->CurrentOutputPointData);
		}

		if (!Context->bSelectionDone)
		{
			return false;
		}

		// If we need the output but would otherwise skip the resource creation, we don't need to run the instance packing part of the processing
		if (!bSkippedDueToReuse)
		{
			FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData = Context->MeshInstancesData.Last();

			if (!Context->bAnimSelectionExtracted)
			{
				ExtractAnimationSequenceIndices(Context, Settings->SequenceIndexAttribute, Context->CurrentPointData, InstanceListData.MeshInstances);
				Context->bAnimSelectionExtracted = true;

				if (Context->ShouldStop())
				{
					return false;
				}
			}

			TArray<FPCGPackedCustomData>& PackedCustomData = InstanceListData.PackedCustomData;
			const TArray<FPCGMeshInstanceList>& MeshInstances = InstanceListData.MeshInstances;

			if (PackedCustomData.Num() != MeshInstances.Num())
			{
				PackedCustomData.SetNum(MeshInstances.Num());
			}

			if (Settings->InstancePackerParameters)
			{
				for (int32 InstanceListIndex = 0; InstanceListIndex < MeshInstances.Num(); ++InstanceListIndex)
				{
					Settings->InstancePackerParameters->PackInstances(*Context, Context->CurrentPointData, MeshInstances[InstanceListIndex], PackedCustomData[InstanceListIndex]);
				}
			}
		}

		// We're done - cleanup for next iteration if we still have time
		++Context->CurrentInputIndex;
		Context->ResetInputIterationData();

		// Continue on to next iteration if there is time left, otherwise, exit here
		if (Context->AsyncState.ShouldStop() && Context->CurrentInputIndex < Inputs.Num())
		{
			return false;
		}
	}

	IPCGAsyncLoadingContext* AsyncLoadingContext = static_cast<IPCGAsyncLoadingContext*>(Context);

	if (Context->CurrentInputIndex == Inputs.Num() && !AsyncLoadingContext->WasLoadRequested() && !Context->MeshInstancesData.IsEmpty() && !Settings->bSynchronousLoad)
	{
		TArray<FSoftObjectPath> ObjectsToLoad;
		for (const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceData : Context->MeshInstancesData)
		{
			for (const FPCGMeshInstanceList& MeshInstanceList : InstanceData.MeshInstances)
			{
				const FPCGSoftSkinnedMeshComponentDescriptor& Descriptor = MeshInstanceList.GetDescriptor<FPCGSkinnedMeshDescriptorWrapper>();

				if (!Descriptor.SkinnedAsset.IsNull())
				{
					ObjectsToLoad.AddUnique(Descriptor.SkinnedAsset.ToSoftObjectPath());
				}

				if (!Descriptor.TransformProvider.IsNull())
				{
					ObjectsToLoad.AddUnique(Descriptor.TransformProvider.ToSoftObjectPath());
				}

			#if 0 // AB-TODO
				for (const TSoftObjectPtr<UMaterialInterface>& OverrideMaterial : Descriptor.OverrideMaterials)
				{
					if (!OverrideMaterial.IsNull())
					{
						ObjectsToLoad.AddUnique(OverrideMaterial.ToSoftObjectPath());
					}
				}

			#endif
			}
		}

		return AsyncLoadingContext->RequestResourceLoad(Context, std::move(ObjectsToLoad), /*bAsynchronous=*/true);
	}

	return true;
}

bool FPCGSkinnedMeshSpawnerElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSkinnedMeshSpawnerElement::Execute);
	FPCGSkinnedMeshSpawnerContext* Context = static_cast<FPCGSkinnedMeshSpawnerContext*>(InContext);
	const UPCGSkinnedMeshSpawnerSettings* Settings = Context->GetInputSettings<UPCGSkinnedMeshSpawnerSettings>();
	check(Settings && !Settings->ShouldExecuteOnGPU());

#if WITH_EDITOR
	FScopedTransaction Transaction(LOCTEXT("AddISKM", "Adding ISKM/instances to an ISKM from PCG"), Context->ExecutionSource.Get() && Context->ExecutionSource->GetExecutionState().UseTransactions());
#endif

	while(!Context->MeshInstancesData.IsEmpty())
	{
		const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceList = Context->MeshInstancesData.Last();
		check(Context->bSkippedDueToReuse || InstanceList.MeshInstances.Num() == InstanceList.PackedCustomData.Num());

		const bool bTargetActorValid = (InstanceList.TargetActor && IsValid(InstanceList.TargetActor));

		if (bTargetActorValid)
		{
			while (Context->CurrentDataIndex < InstanceList.MeshInstances.Num())
			{
				const FPCGMeshInstanceList& MeshInstance = InstanceList.MeshInstances[Context->CurrentDataIndex];
				// We always have mesh instances, but if we are in re-use, we don't compute the packed custom data.
				const FPCGPackedCustomData* PackedCustomData = InstanceList.PackedCustomData.IsValidIndex(Context->CurrentDataIndex) ? &InstanceList.PackedCustomData[Context->CurrentDataIndex] : nullptr;
				SpawnSkinnedMeshInstances(Context, MeshInstance, InstanceList.TargetActor, PackedCustomData);

				const FPCGSoftSkinnedMeshComponentDescriptor& MeshInstanceDescriptor = MeshInstance.GetDescriptor<FPCGSkinnedMeshDescriptorWrapper>();

				// Now that the mesh is loaded/spawned, set the bounds to out points if requested.
				if (MeshInstanceDescriptor.SkinnedAsset.IsLoaded() && Settings->bApplyMeshBoundsToPoints)
				{
					if (TMap<UPCGBasePointData*, TArray<int32>>* OutPointDataToPointIndex = Context->MeshToOutPoints.Find(MeshInstanceDescriptor.SkinnedAsset))
					{
						const FBox Bounds = MeshInstanceDescriptor.SkinnedAsset->GetBounds().GetBox();
						for (TPair<UPCGBasePointData*, TArray<int32>>& It : *OutPointDataToPointIndex)
						{
							check(It.Key);

							TPCGValueRange<FVector> BoundsMinRange = It.Key->GetBoundsMinValueRange();
							TPCGValueRange<FVector> BoundsMaxRange = It.Key->GetBoundsMaxValueRange();

							for (int32 Index : It.Value)
							{
								BoundsMinRange[Index] = Bounds.Min;
								BoundsMaxRange[Index] = Bounds.Max;
							}
						}
					}
				}

				++Context->CurrentDataIndex;

				if (Context->AsyncState.ShouldStop())
				{
					break;
				}
			}
		}

		if (!bTargetActorValid || Context->CurrentDataIndex == InstanceList.MeshInstances.Num())
		{
			Context->MeshInstancesData.RemoveAtSwap(Context->MeshInstancesData.Num() - 1);
			Context->CurrentDataIndex = 0;
		}

		if (Context->AsyncState.ShouldStop())
		{
			break;
		}
	}

	const bool bFinishedExecution = Context->MeshInstancesData.IsEmpty();
	if (bFinishedExecution)
	{
		{
			// We finished executing, make sure to add information needed to compare against full reuse
			const int32 CrcReuseCount = Context->UsedResources.bMergedResources ? INDEX_NONE : Context->UsedResources.Resources.Num();

			for (TWeakObjectPtr<UPCGManagedISKMComponent> WeakManagedResource : Context->UsedResources.Resources)
			{
				if (UPCGManagedISKMComponent* ManagedResource = WeakManagedResource.Get())
				{
					ManagedResource->SetCrcReuseCount(CrcReuseCount);
				}
			}
		}

		if (AActor* TargetActor = Settings->TargetActor.Get() ? Settings->TargetActor.Get() : Context->GetTypedExecutionTarget<AActor>())
		{
			for (UFunction* Function : PCGHelpers::FindUserFunctions(TargetActor->GetClass(), Settings->PostProcessFunctionNames, { UPCGFunctionPrototypes::GetPrototypeWithNoParams() }, Context))
			{
				TargetActor->ProcessEvent(Function, nullptr);
			}
		}
	}

	return bFinishedExecution;
}

bool FPCGSkinnedMeshSpawnerElement::CanExecuteOnlyOnMainThread(FPCGContext* Context) const
{
	// PrepareData can call UPCGManagedComponent::MarkAsReused which registers the mesh component, which can go into Chaos code that asserts if not on main thread.
	// TODO: We can likely re-enable multi-threading for PrepareData if we move the call to MarkAsReused to Execute. There should hopefully not be
	// wider contention on resources resources are not shared across nodes and are also per-component.
	return !Context || Context->CurrentPhase == EPCGExecutionPhase::Execute || Context->CurrentPhase == EPCGExecutionPhase::PrepareData;
}

void FPCGSkinnedMeshSpawnerElement::ExtractAnimationSequenceIndices(
	FPCGContext* InContext,
	const FPCGAttributePropertyInputSelector& InSequenceIndexAttribute,
	const UPCGBasePointData* InPointData,
	TArrayView<FPCGMeshInstanceList> InOutMeshInstances) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSkinnedMeshSpawnerElement::ExtractAnimationSequenceIndices);

	if (!InPointData || !InPointData->Metadata || InOutMeshInstances.IsEmpty())
	{
		return;
	}

	const FPCGAttributePropertyInputSelector SequenceSelector = InSequenceIndexAttribute.CopyAndFixLast(InPointData);
	const FName SequenceAttributeName = SequenceSelector.GetAttributeName();

	if (SequenceAttributeName == NAME_None || !InPointData->Metadata->HasAttribute(SequenceAttributeName))
	{
		return;
	}

	TArray<int32> PointSequenceIndices;
	if (!PCGAttributeAccessorHelpers::ExtractAllValues(InPointData, SequenceSelector, PointSequenceIndices, InContext) || PointSequenceIndices.IsEmpty())
	{
		return;
	}

	for (FPCGMeshInstanceList& InstanceList : InOutMeshInstances)
	{
		// Instances record the point they came from, so the value is scattered rather than copied straight across.
		InstanceList.AnimationIndices.Reset(InstanceList.InstancesIndices.Num());

		for (int32 PointIndex : InstanceList.InstancesIndices)
		{
			InstanceList.AnimationIndices.Emplace(PointSequenceIndices.IsValidIndex(PointIndex) ? PointSequenceIndices[PointIndex] : INDEX_NONE);
		}
	}
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
// deprecated
void FPCGSkinnedMeshSpawnerElement::SpawnSkinnedMeshInstances(FPCGSkinnedMeshSpawnerContext* Context, const FPCGSkinnedMeshInstanceList& InstanceList, AActor* TargetActor, const FPCGSkinnedMeshPackedCustomData* InPackedCustomData) const
{
	FPCGMeshInstanceList ConvertedInstanceList(InstanceList.Descriptor);
	ConvertedInstanceList.AttributePartitionIndex = InstanceList.AttributePartitionIndex;
	ConvertedInstanceList.PointData = InstanceList.PointData;
	ConvertedInstanceList.InstancesIndices = InstanceList.InstancePointIndices;

	ConvertedInstanceList.Instances.Reserve(InstanceList.Instances.Num());
	ConvertedInstanceList.AnimationIndices.Reserve(InstanceList.Instances.Num());

	for (const FPCGSkinnedMeshInstance& Instance : InstanceList.Instances)
	{
		ConvertedInstanceList.Instances.Emplace(Instance.Transform);
		ConvertedInstanceList.AnimationIndices.Emplace(Instance.AnimationIndex);
	}

	FPCGPackedCustomData ConvertedPackedCustomData;

	if (InPackedCustomData)
	{
		ConvertedPackedCustomData.NumCustomDataFloats = InPackedCustomData->NumCustomDataFloats;
		ConvertedPackedCustomData.CustomData = InPackedCustomData->CustomData;
	}

	SpawnSkinnedMeshInstances(Context, ConvertedInstanceList, TargetActor, InPackedCustomData ? &ConvertedPackedCustomData : nullptr);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void FPCGSkinnedMeshSpawnerElement::SpawnSkinnedMeshInstances(FPCGSkinnedMeshSpawnerContext* Context, const FPCGMeshInstanceList& InstanceList, AActor* TargetActor, const FPCGPackedCustomData* InPackedCustomData) const
{
	// Populate the mesh component from the previously prepared entries
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSkinnedMeshSpawnerElement::Execute::PopulateAB);

	if (InstanceList.Instances.Num() == 0)
	{
		return;
	}

	const FPCGSoftSkinnedMeshComponentDescriptor& Descriptor = InstanceList.GetDescriptor<FPCGSkinnedMeshDescriptorWrapper>();

	// Will be synchronously loaded if not loaded. But by default it should already have been loaded asynchronously in PrepareData, so this is free.
	USkinnedAsset* LoadedMesh = Descriptor.SkinnedAsset.LoadSynchronous();

	if (!LoadedMesh)
	{
		// Either we have no mesh (so nothing to do) or the mesh couldn't be loaded
		if (Descriptor.SkinnedAsset.IsLoaded())
		{
			PCGE_LOG(Error, GraphAndLog, FText::Format(LOCTEXT("MeshLoadFailed", "Unable to load mesh '{0}'"), FText::FromString(Descriptor.SkinnedAsset.ToString())));
		}

		return;
	}

	// Don't spawn meshes if we reuse the ISMCs, but we still want to be sure that the mesh is loaded at least (for operations downstream).
	if (Context->bSkippedDueToReuse)
	{
		return;
	}

#if 0 // AB-TODO
	for (TSoftObjectPtr<UMaterialInterface> OverrideMaterial : Descriptor.OverrideMaterials)
	{
		// Will be synchronously loaded if not loaded. But by default it should already have been loaded asynchronously in PrepareData, so this is free.
		if (OverrideMaterial.IsValid() && !OverrideMaterial.LoadSynchronous())
		{
			PCGE_LOG(Error, GraphAndLog, FText::Format(LOCTEXT("OverrideMaterialLoadFailed", "Unable to load override material '{0}'"), FText::FromString(OverrideMaterial.ToString())));
			return;
		}
	}
#endif

	// If we spawn the meshes, we should have computed a packed custom data.
	if (!ensure(InPackedCustomData))
	{
		return;
	}

	const FPCGPackedCustomData& PackedCustomData = *InPackedCustomData;

	FPCGSkinnedMeshComponentBuilderParams Params;
	Params.Descriptor = Descriptor;
	Params.NumCustomDataFloats = PackedCustomData.NumCustomDataFloats;
	Params.CustomPrimitiveData = MakeConstArrayView(InstanceList.CustomPrimitiveData);

	// If the root actor we're binding to is movable, then the component should be movable by default
	if (USceneComponent* SceneComponent = TargetActor->GetRootComponent())
	{
		Params.Descriptor.Mobility = SceneComponent->Mobility;
	}

	const UPCGSkinnedMeshSpawnerSettings* Settings = Context->GetInputSettings<UPCGSkinnedMeshSpawnerSettings>();
	check(Settings);

	Params.SettingsCrc = Settings->GetSettingsCrc();
	ensure(Params.SettingsCrc.IsValid());

	// Implementation note: in order to prevent components from merging together when they have tags, we need to incorporate the tags hash
	// into the settings crc. This will make sure we don't select component that don't match up with what we're expecting.
	// However, this validation is potentially too restrictive, as the order and composition of the tags ultimately don't really matter.
	// TODO- improve this, however since this stems from a path where we build those, the ordering of tags could be sorted in other ways.
	if (Params.Descriptor.HasTags())
	{
		const uint32 TagsArrayHash = Params.Descriptor.ComponentTags.IsEmpty() ? 1 : GetTypeHash(Params.Descriptor.ComponentTags);
		const uint32 AdditionalTagsHash = Params.Descriptor.AdditionalCommaSeparatedTags.IsEmpty() ? 1 : GetTypeHash(Params.Descriptor.AdditionalCommaSeparatedTags);
		Params.SettingsCrc.Combine(HashCombine(TagsArrayHash, AdditionalTagsHash));
	}

	UPCGManagedISKMComponent* MISKMC = UPCGActorHelpers::GetOrCreateManagedABMC(TargetActor, Context->ExecutionSource.Get(), Params, Context);

	check(MISKMC);

	// When spawning from different inputs, the dependencies crc will be the same on the same spawner but across multiple spawners it will change and needs
	// to be updated to disable full reuse across multiple spawners.
	if (MISKMC->GetCrc().IsValid() && MISKMC->GetCrc() != Context->DependenciesCrc)
	{
		FPCGCrc UpdatedCrc = MISKMC->GetCrc();
		UpdatedCrc.Combine(Context->DependenciesCrc);
		MISKMC->SetCrc(UpdatedCrc);
		Context->UsedResources.bMergedResources = true;
	}
	else
	{
		MISKMC->SetCrc(Context->DependenciesCrc);
	}

	Context->UsedResources.Resources.Emplace(MISKMC);

	// Keep track of all touched resources in the context, because if the execution is cancelled during the SMS execution
	// we cannot easily guarantee that the state (esp. vs CRCs) is going to be entirely valid
	Context->TouchedResources.Emplace(MISKMC);

	UInstancedSkinnedMeshComponent* ISKMC = MISKMC->GetComponent();
	check(ISKMC);

	// Resolve the transform provider for this instance list (one provider per component). When absent, instances spawn in ref pose.
	int32 ProviderSequenceCount = 0;
	if (!Descriptor.TransformProvider.IsNull())
	{
		UTransformProviderData* TransformProvider = Descriptor.TransformProvider.LoadSynchronous();
		if (TransformProvider)
		{
			ProviderSequenceCount = static_cast<int32>(TransformProvider->GetUniqueAnimationCount(Descriptor.SkinnedAsset.Get()));
			ISKMC->SetTransformProvider(TransformProvider);
		}
		else
		{
			PCGE_LOG(Error, GraphAndLog, FText::Format(LOCTEXT("TransformProviderLoadFailed", "Failed to load transform provider '{0}'; instances on this component will not animate."), FText::FromString(Descriptor.TransformProvider.ToString())));
		}
	}

	const int32 PreExistingInstanceCount = ISKMC->GetInstanceCount();
	const int32 NewInstanceCount = InstanceList.Instances.Num();
	const int32 NumCustomDataFloats = PackedCustomData.NumCustomDataFloats;

	check((ISKMC->GetNumCustomDataFloats() == 0 && PreExistingInstanceCount == 0) || ISKMC->GetNumCustomDataFloats() == NumCustomDataFloats);
	ISKMC->SetNumCustomDataFloats(NumCustomDataFloats);

	// TODO: Remove allocs/copies
	TArray<int32> AnimationIndices;
	AnimationIndices.Reserve(NewInstanceCount);

	for (int32 InstanceIndex = 0; InstanceIndex < NewInstanceCount; ++InstanceIndex)
	{
		// The animation index is the sequence index into the provider. INDEX_NONE means no explicit selection (renders as sequence 0).
		// Any explicit index wraps into the available sequence range, so artists can drive it with a random or computed
		// attribute without needing to know the provider's sequence count up front.
		int32 AnimationIndex = InstanceList.AnimationIndices.IsValidIndex(InstanceIndex) ? InstanceList.AnimationIndices[InstanceIndex] : INDEX_NONE;
		if (AnimationIndex != INDEX_NONE && ProviderSequenceCount > 0)
		{
			AnimationIndex = AnimationIndex % ProviderSequenceCount;
		}
		AnimationIndices.Emplace(AnimationIndex);
	}

	// Populate the instances
	TArray<FPrimitiveInstanceId> NewIds = ISKMC->AddInstances(InstanceList.Instances, AnimationIndices, /*bShouldReturnIndices=*/true, /*bWorldSpace=*/true);

	// Copy new CustomData into the ABMC PerInstanceSMCustomData
	if (NumCustomDataFloats > 0)
	{
		for (int32 NewIndex = 0; NewIndex < NewInstanceCount; ++NewIndex)
		{
			ISKMC->SetCustomData(NewIds[NewIndex], MakeArrayView(&PackedCustomData.CustomData[NewIndex * NumCustomDataFloats], NumCustomDataFloats));
		}
	}

	ISKMC->UpdateBounds();
	ISKMC->OptimizeInstanceData();

	{
		PCGE_LOG(Verbose, LogOnly, FText::Format(LOCTEXT("GenerationInfo", "Added {0} instances of '{1}' on actor '{2}'"),
			InstanceList.Instances.Num(), FText::FromString(Descriptor.SkinnedAsset->GetFName().ToString()), FText::FromString(TargetActor->GetFName().ToString())));
	}
}

void FPCGSkinnedMeshSpawnerElement::AbortInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSkinnedMeshSpawnerElement::AbortInternal);
	// It is possible to Abort a ready task with no context yet
	if (!InContext)
	{
		return;
	}

	FPCGSkinnedMeshSpawnerContext* Context = static_cast<FPCGSkinnedMeshSpawnerContext*>(InContext);

	// Any resources we've touched during the execution of this node can potentially be in a "not-quite complete state" especially if we have multiple sources of data writing to the same ISMC.
	// In this case, we're aiming to mark the resources as "Unused" so they are picked up to be removed during the component's OnProcessGraphAborted, which is why we call Release here.
	for (TWeakObjectPtr<UPCGManagedISKMComponent> ManagedResource : Context->TouchedResources)
	{
		if(ManagedResource.IsValid())
		{
			TSet<TSoftObjectPtr<AActor>> Dummy;
			ManagedResource->Release(/*bHardRelease=*/false, Dummy);
		}
	}
}

void UPCGSkinnedMeshSpawnerSettings::PostLoad()
{
	Super::PostLoad();

	const EObjectFlags Flags = GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional;

#if WITH_EDITOR
	MigrateLegacyMeshSelector();
#endif // WITH_EDITOR

	PostLoadMeshSelector();

#if WITH_EDITOR
	MigrateLegacyInstancePacker();
#endif // WITH_EDITOR

	if (!InstancePackerParameters)
	{
		RefreshInstancePacker();
	}
	else
	{
		InstancePackerParameters->SetFlags(Flags);
	}

#if WITH_EDITOR
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (!SkinnedMeshComponentPropertyOverrides.IsEmpty())
	{
		ComponentPropertyOverrides = MoveTemp(SkinnedMeshComponentPropertyOverrides);
		SkinnedMeshComponentPropertyOverrides.Reset();
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif // WITH_EDITOR
}

#if WITH_EDITOR
void UPCGSkinnedMeshSpawnerSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) 
{
	if (PropertyChangedEvent.Property)
	{
		if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, InstancePackerType))
		{
			RefreshInstancePacker();
		}
		else if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, MeshSelector))
		{
			RefreshMeshSelectorState();
		}
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
}

bool UPCGSkinnedMeshSpawnerSettings::CanEditChange(const FProperty* InProperty) const
{
	return Super::CanEditChange(InProperty);
}
#endif

#if WITH_EDITOR
void UPCGSkinnedMeshSpawnerSettings::MigrateLegacyMeshSelector()
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (!MeshSelectorParameters)
	{
		return;
	}

	FPCGMeshSelectorByAttributeStruct Selector;
	Selector.MeshAttribute = MeshSelectorParameters->MeshAttribute;
	Selector.bUseAttributeMaterialOverrides = MeshSelectorParameters->bUseAttributeMaterialOverrides;
	Selector.MaterialOverrideAttributes = MeshSelectorParameters->MaterialOverrideAttributes;
	Selector.TemplateDescriptor.InitializeAs<FPCGSkinnedMeshDescriptorWrapper>(MeshSelectorParameters->TemplateDescriptor);

	// Overwrites whatever the constructor defaulted: the legacy selector is the authored data.
	MeshSelector.InitializeAs<FPCGMeshSelectorByAttributeStruct>(MoveTemp(Selector));

	MeshSelectorParameters = nullptr;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void UPCGSkinnedMeshSpawnerSettings::MigrateLegacyInstancePacker()
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (InstancePackerType || !InstanceDataPackerType)
	{
		return;
	}

	if (InstanceDataPackerType == UPCGSkinnedMeshInstanceDataPackerByAttribute::StaticClass())
	{
		InstancePackerType = UPCGInstanceDataPackerByAttribute::StaticClass();
	}
	else if (InstanceDataPackerType == UPCGSkinnedMeshInstanceDataPackerByRegex::StaticClass())
	{
		InstancePackerType = UPCGInstanceDataPackerByRegex::StaticClass();
	}
	else
	{
		// Anything else is a user-authored subclass, which has no shared equivalent to map onto. Leaving the packer
		// unset spawns without custom data rather than silently packing something different.
		UE_LOGF(LogPCG, Warning, "[%ls] Instance data packer '%ls' has no shared equivalent and was cleared. Reparent it to a UPCGInstanceDataPackerBase subclass and set it again.",
			*GetName(), *InstanceDataPackerType->GetName());
	}

	RefreshInstancePacker();

	if (const UPCGSkinnedMeshInstanceDataPackerByAttribute* LegacyByAttribute = Cast<UPCGSkinnedMeshInstanceDataPackerByAttribute>(InstanceDataPackerParameters))
	{
		if (UPCGInstanceDataPackerByAttribute* ByAttribute = Cast<UPCGInstanceDataPackerByAttribute>(InstancePackerParameters))
		{
			ByAttribute->AttributeSelectors = LegacyByAttribute->AttributeSelectors;
		}
	}
	else if (const UPCGSkinnedMeshInstanceDataPackerByRegex* LegacyByRegex = Cast<UPCGSkinnedMeshInstanceDataPackerByRegex>(InstanceDataPackerParameters))
	{
		if (UPCGInstanceDataPackerByRegex* ByRegex = Cast<UPCGInstanceDataPackerByRegex>(InstancePackerParameters))
		{
			ByRegex->RegexPatterns = LegacyByRegex->RegexPatterns;
		}
	}

	InstanceDataPackerType = nullptr;
	InstanceDataPackerParameters = nullptr;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}
#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
