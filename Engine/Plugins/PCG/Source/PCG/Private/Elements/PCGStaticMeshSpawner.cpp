// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGStaticMeshSpawner.h"

#include "PCGCustomVersion.h"
#include "PCGManagedResource.h"
#include "Compute/PCGComputeCommon.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGSpatialData.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Helpers/PCGActorHelpers.h"
#include "Helpers/PCGHelpers.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "MeshSelectors/PCGMeshSelectorByAttributeStruct.h"
#include "MeshSelectors/PCGMeshSelectorPrimitiveDataStruct.h"

#include "GrassInstancedStaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Graph/DataOverride/PCGDataOverride.h"
#include "Materials/MaterialInterface.h"
#include "UObject/Package.h"

#if WITH_EDITOR
#include "ScopedTransaction.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGStaticMeshSpawner)

#define LOCTEXT_NAMESPACE "PCGStaticMeshSpawnerElement"

#if WITH_EDITOR
FText UPCGStaticMeshSpawnerSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Static Mesh Spawner");
}

void UPCGStaticMeshSpawnerSettings::ApplyDeprecation(UPCGNode* InOutNode)
{
	check(InOutNode);

	if (DataVersion < FPCGCustomVersion::StaticMeshSpawnerApplyMeshBoundsToPointsByDefault)
	{
		UE_LOGF(LogPCG, Log, "Static Mesh Spawner node migrated from an older version. Disabling 'ApplyMeshBoundsToPoints' by default to match previous behavior.");
		bApplyMeshBoundsToPoints = false;
	}

	Super::ApplyDeprecation(InOutNode);
}

#endif

FPCGElementPtr UPCGStaticMeshSpawnerSettings::CreateElement() const
{
	return MakeShared<FPCGStaticMeshSpawnerElement>();
}

UClass* FPCGStaticMeshSpawnerElement::GetManagedResourceClass() const
{
	return UPCGManagedISMComponent::StaticClass();
}

FPCGContext* FPCGStaticMeshSpawnerElement::CreateContext()
{
	return new FPCGMeshSpawnerContextBase();
}

bool FPCGStaticMeshSpawnerElement::PrepareDataInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGStaticMeshSpawnerElement::PrepareDataInternal);
	// TODO : time-sliced implementation
	FPCGMeshSpawnerContextBase* Context = static_cast<FPCGMeshSpawnerContextBase*>(InContext);
	const UPCGStaticMeshSpawnerSettings* Settings = Context->GetInputSettings<UPCGStaticMeshSpawnerSettings>();
	check(Settings);

	if (!Settings->GetMeshSelector())
	{
		PCGE_LOG(Error, GraphAndLog, LOCTEXT("InvalidMeshSelectorInstance", "No mesh selector is set on the Static Mesh Spawner"));
		return true;
	}

	IPCGGraphExecutionSource* ExecutionSource = Context->ExecutionSource.Get();
	if (!ExecutionSource)
	{
		return true;
	}

#if WITH_EDITOR
	// In editor, we always want to generate this data for inspection & to prevent caching issues
	const bool bGenerateOutput = true;
#else
	const bool bGenerateOutput = Context->Node && Context->Node->IsOutputPinConnected(PCGPinConstants::DefaultOutputLabel);
#endif

	PrepareResourceReuse(Context);
	bool& bSkippedDueToReuse = Context->bSkippedDueToReuse;

	// Early out - if we've established we could reuse resources and there is no need to generate an output, quit now
	if (!bGenerateOutput && bSkippedDueToReuse)
	{
		return true;
	}

	// perform mesh selection
	TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	TArray<FPCGTaggedData> PrimitiveTableInputs = Context->InputData.GetInputsByPin(PCGMeshSpawner::PrimitiveTablePinLabel);

	if (PrimitiveTableInputs.Num() > 1)
	{
		PCGLog::InputOutput::LogFirstInputOnlyWarning(PCGMeshSpawner::PrimitiveTablePinLabel, Context);
	}

	const FPCGTaggedData* PrimitiveTableInput = !PrimitiveTableInputs.IsEmpty() ? &PrimitiveTableInputs[0] : nullptr;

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

			const FPCGCrc DataCrc = PrepareInputResourceReuse(Context, Input, PrimitiveTableInput);

			if (bGenerateOutput)
			{
				FPCGTaggedData& Output = Outputs.Add_GetRef(Input);

				UPCGBasePointData* OutputPointData = FPCGContext::NewPointData_AnyThread(Context);

				// @todo_pcg: this could probably be inherited, since not all selectors output all points this works for now.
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

			if (bGenerateOutput || !Context->bCurrentDataSkippedDueToReuse)
			{
				FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData = Context->MeshInstancesData.Emplace_GetRef();
				InstanceListData.TargetActor = TargetActor;
				InstanceListData.SpatialData = PointData;
				InstanceListData.DataCrc = DataCrc;
				InstanceListData.bSkippedDueToReuse = Context->bSkippedDueToReuse || Context->bCurrentDataSkippedDueToReuse;

				Context->CurrentPointData = PointData;
				Context->bCurrentInputSetup = true;
			}
			else
			{
				// skip selection
				Context->bSelectionDone = true;
			}
		}

		// TODO: If we know we re-use the ISMCs, we should not run the Selection, as it can be pretty costly.
		// At the moment, the selection is filling the output point data, so it is necessary to run it. But we should just hit the cache in that case.
		if (!Context->bSelectionDone)
		{
			check(Context->CurrentPointData);
			const FPCGMeshSelectorStructBase* Selector = Settings->GetMeshSelector();
			check(Selector);
			Context->bSelectionDone = Selector->SelectMeshInstances(*Context, Settings, Context->CurrentPointData, Context->MeshInstancesData.Last().MeshInstances, Context->CurrentOutputPointData);
		}

		if (!Context->bSelectionDone)
		{
			return false;
		}

		// If we need the output but would otherwise skip the resource creation, we don't need to run the instance packing part of the processing
		if (!bSkippedDueToReuse && !Context->bCurrentDataSkippedDueToReuse)
		{
			TArray<FPCGPackedCustomData>& PackedCustomData = Context->MeshInstancesData.Last().PackedCustomData;
			const TArray<FPCGMeshInstanceList>& MeshInstances = Context->MeshInstancesData.Last().MeshInstances;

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
				const FPCGMeshDescriptorWrapperBase* DescriptorWrapper = MeshInstanceList.DescriptorWrapper.GetPtr();
				if (!DescriptorWrapper)
				{
					continue;
				}

				const FSoftObjectPath MeshPath = DescriptorWrapper->GetMeshPath();
				if (!MeshPath.IsNull())
				{
					ObjectsToLoad.AddUnique(MeshPath);
				}

				for (const TSoftObjectPtr<UMaterialInterface>& OverrideMaterial : DescriptorWrapper->GetOverrideMaterials())
				{
					if (!OverrideMaterial.IsNull())
					{
						ObjectsToLoad.AddUnique(OverrideMaterial.ToSoftObjectPath());
					}
				}
			}
		}

		return AsyncLoadingContext->RequestResourceLoad(Context, std::move(ObjectsToLoad), /*bAsynchronous=*/true);
	}

	return true;
}

bool FPCGStaticMeshSpawnerElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGStaticMeshSpawnerElement::Execute);
	FPCGMeshSpawnerContextBase* Context = static_cast<FPCGMeshSpawnerContextBase*>(InContext);
	const UPCGStaticMeshSpawnerSettings* Settings = Context->GetInputSettings<UPCGStaticMeshSpawnerSettings>();
	check(Settings && !Settings->ShouldExecuteOnGPU());

#if WITH_EDITOR
	FScopedTransaction Transaction(LOCTEXT("AddISM", "Adding ISM/instances to an ISM from PCG"), Context->ExecutionSource.Get() && Context->ExecutionSource->GetExecutionState().UseTransactions());
#endif

	while(!Context->MeshInstancesData.IsEmpty())
	{
		const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceList = Context->MeshInstancesData.Last();
		check(InstanceList.bSkippedDueToReuse || InstanceList.MeshInstances.Num() == InstanceList.PackedCustomData.Num());

		const bool bTargetActorValid = (InstanceList.TargetActor && IsValid(InstanceList.TargetActor));

		if (bTargetActorValid)
		{
			while (Context->CurrentDataIndex < InstanceList.MeshInstances.Num())
			{
				const FPCGMeshInstanceList& MeshInstance = InstanceList.MeshInstances[Context->CurrentDataIndex];
				// We always have mesh instances, but if we are in re-use, we don't compute the packed custom data.
				const FPCGPackedCustomData* PackedCustomData = InstanceList.PackedCustomData.IsValidIndex(Context->CurrentDataIndex) ? &InstanceList.PackedCustomData[Context->CurrentDataIndex] : nullptr;
				SpawnStaticMeshInstances(Context, InstanceList, MeshInstance, PackedCustomData);

				// Now that the mesh is loaded/spawned, set the bounds to out points if requested.
				const FPCGSoftISMComponentDescriptor& MeshDescriptor = MeshInstance.GetDescriptor<FPCGStaticMeshDescriptorWrapper>();
				if (MeshDescriptor.StaticMesh.IsLoaded() && Settings->bApplyMeshBoundsToPoints)
				{
					if (TMap<UPCGBasePointData*, TArray<int32>>* OutPointDataToPointIndex = Context->MeshToOutPoints.Find(MeshDescriptor.StaticMesh))
					{
						const FBox Bounds = MeshDescriptor.StaticMesh->GetBoundingBox();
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
		FinalizeResourceReuse(Context);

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

bool FPCGStaticMeshSpawnerElement::CanExecuteOnlyOnMainThread(FPCGContext* Context) const
{
	// PrepareData can call UPCGManagedComponent::MarkAsReused which registers the ISMC, which can go into Chaos code that asserts if not on main thread.
	// TODO: We can likely re-enable multi-threading for PrepareData if we move the call to MarkAsReused to Execute. There should hopefully not be
	// wider contention on resources resources are not shared across nodes and are also per-component.
	return !Context || Context->CurrentPhase == EPCGExecutionPhase::Execute || Context->CurrentPhase == EPCGExecutionPhase::PrepareData;
}

void FPCGStaticMeshSpawnerElement::SpawnStaticMeshInstances(FPCGMeshSpawnerContextBase* Context, const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData, const FPCGMeshInstanceList& InstanceList, const FPCGPackedCustomData* InPackedCustomData) const
{
	// Populate the (H)ISM from the previously prepared entries
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGStaticMeshSpawnerElement::Execute::PopulateISMs);

	AActor* TargetActor = InstanceListData.TargetActor;
	const FPCGCrc& DataCrc = InstanceListData.DataCrc;
	const bool bSkippedDueToReuse = InstanceListData.bSkippedDueToReuse;

	if (InstanceList.Instances.Num() == 0)
	{
		return;
	}
	
	const FPCGSoftISMComponentDescriptor& Descriptor = InstanceList.GetDescriptor<FPCGStaticMeshDescriptorWrapper>();

	if (Descriptor.ComponentClass && Descriptor.ComponentClass->IsChildOf<UGrassInstancedStaticMeshComponent>())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("NoSupportForGrassComponent", "Grass Instanced Static Mesh Component are not meant to be used outside of the landscape grass system, and are not supported by PCG."), Context);
		return;
	}

	// Will be synchronously loaded if not loaded. But by default it should already have been loaded asynchronously in PrepareData, so this is free.
	UStaticMesh* LoadedMesh = Descriptor.StaticMesh.LoadSynchronous();

	if (!LoadedMesh)
	{
		// Either we have no mesh (so nothing to do) or the mesh couldn't be loaded
		if (Descriptor.StaticMesh.IsLoaded())
		{
			PCGE_LOG(Error, GraphAndLog, FText::Format(LOCTEXT("MeshLoadFailed", "Unable to load mesh '{0}'"), FText::FromString(Descriptor.StaticMesh.ToString())));
		}

		return;
	}

	// Don't spawn meshes if we reuse the ISMCs, but we still want to be sure that the mesh is loaded at least (for operations downstream).
	if (bSkippedDueToReuse)
	{
		return;
	}

	for (TSoftObjectPtr<UMaterialInterface> OverrideMaterial : Descriptor.OverrideMaterials)
	{
		// Will be synchronously loaded if not loaded. But by default it should already have been loaded asynchronously in PrepareData, so this is free.
		if (!OverrideMaterial.IsNull() && !OverrideMaterial.LoadSynchronous())
		{
			PCGE_LOG(Error, GraphAndLog, FText::Format(LOCTEXT("OverrideMaterialLoadFailed", "Unable to load override material '{0}'"), FText::FromString(OverrideMaterial.ToString())));
			return;
		}
	}

	// If we spawn the meshes, we should have computed a packed custom data.
	if (!ensure(InPackedCustomData))
	{
		return;
	}

	const FPCGPackedCustomData& PackedCustomData = *InPackedCustomData;

	FPCGISMComponentBuilderParams Params;
	Params.Descriptor = Descriptor;
	Params.NumCustomDataFloats = PackedCustomData.NumCustomDataFloats;
	Params.CustomPrimitiveData = MakeConstArrayView(InstanceList.CustomPrimitiveData);

	// If the root actor we're binding to is movable, then the ISMC should be movable by default
	if (USceneComponent* SceneComponent = TargetActor->GetRootComponent())
	{
		Params.Descriptor.Mobility = SceneComponent->Mobility;
	}

	const UPCGStaticMeshSpawnerSettings* Settings = Context->GetInputSettings<UPCGStaticMeshSpawnerSettings>();
	check(Settings);

	Params.SettingsCrc = Settings->GetSettingsCrc();
	ensure(Params.SettingsCrc.IsValid());

	// Enforce selection limitation when getting the MISMC based on whether we want to share the ISM or not.
	if (!Settings->bAllowMergeDifferentDataInSameInstancedComponents)
	{
		Params.DataCrc = DataCrc;
	}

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

	Params.bAllowDescriptorChanges = Settings->bAllowDescriptorChanges;

	IPCGGraphExecutionSource* ExecutionSource = Context->ExecutionSource.Get();
	if (!ensure(ExecutionSource))
	{
		return;
	}

	UPCGManagedISMComponent* MISMC = UPCGActorHelpers::GetOrCreateManagedISMC(TargetActor, ExecutionSource, Params, Context);

	check(MISMC);

	ensure(Settings->bAllowMergeDifferentDataInSameInstancedComponents || !MISMC->GetDataCrc().IsValid() && MISMC->GetComponent() && MISMC->GetComponent()->GetNumInstances() == 0);

	TrackResource(Context, MISMC, DataCrc);

	UInstancedStaticMeshComponent* ISMC = MISMC->GetComponent();
	check(ISMC);

	const int32 PreExistingInstanceCount = ISMC->GetInstanceCount();
	const int32 NewInstanceCount = InstanceList.Instances.Num();
	const int32 NumCustomDataFloats = PackedCustomData.NumCustomDataFloats;

	check((ISMC->NumCustomDataFloats == 0 && PreExistingInstanceCount == 0) || ISMC->NumCustomDataFloats == NumCustomDataFloats);
	ISMC->SetNumCustomDataFloats(NumCustomDataFloats);

	// The index in ISMC PerInstanceSMCustomData where we should pick up to begin inserting new floats
	const int32 PreviousCustomDataOffset = PreExistingInstanceCount * NumCustomDataFloats;

	// Populate the ISM instances
	ISMC->AddInstances(InstanceList.Instances, /*bShouldReturnIndices=*/false, /*bWorldSpace=*/true);

	// Copy new CustomData into the ISMC PerInstanceSMCustomData
	if (NumCustomDataFloats > 0)
	{
		check(PreviousCustomDataOffset + PackedCustomData.CustomData.Num() == ISMC->PerInstanceSMCustomData.Num());
		for (int32 NewIndex = 0; NewIndex < NewInstanceCount; ++NewIndex)
		{
			ISMC->SetCustomData(PreExistingInstanceCount + NewIndex, MakeArrayView(&PackedCustomData.CustomData[NewIndex * NumCustomDataFloats], NumCustomDataFloats));
		}
	}

	ISMC->UpdateBounds();

	{
		PCGE_LOG(Verbose, LogOnly, FText::Format(LOCTEXT("GenerationInfo", "Added {0} instances of '{1}' on actor '{2}'"),
			InstanceList.Instances.Num(), FText::FromString(Descriptor.StaticMesh->GetFName().ToString()), FText::FromString(TargetActor->GetFName().ToString())));
	}
}

EPCGDataOverridePhase FPCGStaticMeshSpawnerElement::GetDataOverridePhase() const
{
	return EPCGDataOverridePhase::PrepareData;
}

void FPCGStaticMeshSpawnerElement::AbortInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGStaticMeshSpawnerElement::AbortInternal);
	// It is possible to Abort a ready task with no context yet
	if (!InContext)
	{
		return;
	}

	FPCGMeshSpawnerContextBase* Context = static_cast<FPCGMeshSpawnerContextBase*>(InContext);

	ReleaseTouchedResources(Context);
}

void UPCGStaticMeshSpawnerSettings::PostLoad()
{
	Super::PostLoad();

	const EObjectFlags Flags = GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional;

#if WITH_EDITOR
	MigrateLegacyMeshSelector();
#endif // WITH_EDITOR

	PostLoadMeshSelector();

	if (!InstancePackerParameters)
	{
		RefreshInstancePacker();
	}
	else
	{
		InstancePackerParameters->SetFlags(Flags);
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (!StaticMeshComponentPropertyOverrides.IsEmpty())
	{
		ComponentPropertyOverrides = MoveTemp(StaticMeshComponentPropertyOverrides);
		StaticMeshComponentPropertyOverrides.Reset();
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void UPCGStaticMeshSpawnerSettings::RefreshMeshSelectorState()
{
	Super::RefreshMeshSelectorState();

#if WITH_EDITOR
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	// The legacy object only backs the legacy selector, so picking any other selector drops it.
	if (MeshSelectorParameters && !MeshSelector.GetPtr<FPCGMeshSelectorLegacyObjectStruct>())
	{
		MeshSelectorParameters = nullptr;
		MeshSelectorType = nullptr;
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif // WITH_EDITOR
}

#if WITH_EDITOR
TArray<FPCGSettingsOverridableParam> UPCGStaticMeshSpawnerSettings::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> OverridableParams = Super::GatherOverridableParams();
	OverridableParams.RemoveAll([](const FPCGSettingsOverridableParam& Param)
	{
		return !Param.PropertiesNames.IsEmpty() && Param.PropertiesNames[0] == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, SequenceIndexAttribute);
	});
	return OverridableParams;
}

void UPCGStaticMeshSpawnerSettings::MigrateLegacyMeshSelector()
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (!MeshSelectorParameters)
	{
		return;
	}

	// PostLoad order between an object and its subobjects is not guaranteed, and the selector applies its own deprecations to the data read below.
	MeshSelectorParameters->ConditionalPostLoad();

	if (MeshSelectorParameters->MigrateToMeshSelectorStruct(MeshSelector))
	{
		MeshSelectorParameters = nullptr;
		MeshSelectorType = nullptr;
		return;
	}

	// Selectors with no shared equivalent have nothing to migrate to, so they stay on the deprecated property and keep running.
	UE_LOGF(LogPCG, Warning, "[%ls] Mesh selector '%ls' has no struct equivalent and keeps running through the deprecated selector path. Rebuild the selection using one of the built-in mesh selectors or implement a struct equivalent of the desired selector.",
		*GetPathName(), *MeshSelectorParameters->GetClass()->GetName());

	if (!MeshSelector.GetPtr<FPCGMeshSelectorLegacyObjectStruct>())
	{
		MeshSelector.InitializeAs<FPCGMeshSelectorLegacyObjectStruct>();
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}
#endif // WITH_EDITOR

PRAGMA_DISABLE_DEPRECATION_WARNINGS
void UPCGStaticMeshSpawnerSettings::SetMeshSelectorType(TSubclassOf<UPCGMeshSelectorBase> InMeshSelectorType)
{
	if (!InMeshSelectorType)
	{
		return;
	}

	if (GetDefault<UPCGMeshSelectorBase>(InMeshSelectorType)->MigrateToMeshSelectorStruct(MeshSelector))
	{
		RefreshMeshSelectorState();
	}
	else
	{
		UE_LOGF(LogPCG, Warning, "[%ls] Mesh selector type '%ls' has no shared equivalent, the mesh selector was left unchanged.", *GetName(), *InMeshSelectorType->GetName());
	}
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

#undef LOCTEXT_NAMESPACE
