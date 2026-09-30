// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGSkinnedMeshSpawner.h"

#include "PCGCustomVersion.h"
#include "PCGManagedResource.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGSpatialData.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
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

#if WITH_EDITOR
FText UPCGSkinnedMeshSpawnerSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Instanced Skinned Mesh Spawner");
}

void UPCGSkinnedMeshSpawnerSettings::ApplyDeprecation(UPCGNode* InOutNode)
{
	check(InOutNode);
	Super::ApplyDeprecation(InOutNode);
}

#endif

FPCGElementPtr UPCGSkinnedMeshSpawnerSettings::CreateElement() const
{
	return MakeShared<FPCGSkinnedMeshSpawnerElement>();
}

UClass* FPCGSkinnedMeshSpawnerElement::GetManagedResourceClass() const
{
	return UPCGManagedISKMComponent::StaticClass();
}

FPCGContext* FPCGSkinnedMeshSpawnerElement::CreateContext()
{
	return new FPCGMeshSpawnerContextBase();
}

bool FPCGSkinnedMeshSpawnerElement::PrepareDataInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSkinnedMeshSpawnerElement::PrepareDataInternal);
	// TODO : time-sliced implementation
	FPCGMeshSpawnerContextBase* Context = static_cast<FPCGMeshSpawnerContextBase*>(InContext);
	const UPCGSkinnedMeshSpawnerSettings* Settings = Context->GetInputSettings<UPCGSkinnedMeshSpawnerSettings>();
	check(Settings);

	if (!Settings->GetMeshSelector())
	{
		PCGE_LOG(Error, GraphAndLog, LOCTEXT("InvalidMeshSelectorInstance", "No mesh selector is set on the Skinned Mesh Spawner"));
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
				InstanceListData.bSkippedDueToReuse = bSkippedDueToReuse || Context->bCurrentDataSkippedDueToReuse;

				Context->CurrentPointData = PointData;
				Context->bCurrentInputSetup = true;
			}
			else
			{
				Context->bSelectionDone = true;
			}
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
		if (!bSkippedDueToReuse && !Context->bCurrentDataSkippedDueToReuse)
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

				for (const TSoftObjectPtr<UMaterialInterface>& OverrideMaterial : Descriptor.OverrideMaterials)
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

bool FPCGSkinnedMeshSpawnerElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSkinnedMeshSpawnerElement::Execute);
	FPCGMeshSpawnerContextBase* Context = static_cast<FPCGMeshSpawnerContextBase*>(InContext);
	const UPCGSkinnedMeshSpawnerSettings* Settings = Context->GetInputSettings<UPCGSkinnedMeshSpawnerSettings>();
	check(Settings && !Settings->ShouldExecuteOnGPU());

#if WITH_EDITOR
	FScopedTransaction Transaction(LOCTEXT("AddISKM", "Adding ISKM/instances to an ISKM from PCG"), Context->ExecutionSource.Get() && Context->ExecutionSource->GetExecutionState().UseTransactions());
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
				SpawnSkinnedMeshInstances(Context, InstanceList, MeshInstance, PackedCustomData);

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
void FPCGSkinnedMeshSpawnerElement::SpawnSkinnedMeshInstances(FPCGMeshSpawnerContextBase* Context, const FPCGSkinnedMeshInstanceList& InstanceList, AActor* TargetActor, const FPCGSkinnedMeshPackedCustomData* InPackedCustomData) const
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

	FPCGMeshSpawnerContextBase::FPackedInstanceListData InstanceListData;
	InstanceListData.TargetActor = TargetActor;
	// Callers without per-input identity can only participate in whole-execution reuse.
	InstanceListData.DataCrc = Context->DependenciesCrc;
	InstanceListData.bSkippedDueToReuse = Context->bSkippedDueToReuse;
	SpawnSkinnedMeshInstances(Context, InstanceListData, ConvertedInstanceList, InPackedCustomData ? &ConvertedPackedCustomData : nullptr);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void FPCGSkinnedMeshSpawnerElement::SpawnSkinnedMeshInstances(FPCGMeshSpawnerContextBase* Context, const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData, const FPCGMeshInstanceList& InstanceList, const FPCGPackedCustomData* InPackedCustomData) const
{
	AActor* TargetActor = InstanceListData.TargetActor;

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
	if (InstanceListData.bSkippedDueToReuse)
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

	if (!Settings->bAllowMergeDifferentDataInSameInstancedComponents)
	{
		Params.DataCrc = InstanceListData.DataCrc;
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

	UPCGManagedISKMComponent* MISKMC = UPCGActorHelpers::GetOrCreateManagedABMC(TargetActor, Context->ExecutionSource.Get(), Params, Context);

	check(MISKMC);

	TrackResource(Context, MISKMC, InstanceListData.DataCrc);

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

EPCGDataOverridePhase FPCGSkinnedMeshSpawnerElement::GetDataOverridePhase() const
{
	// Apply manual data overrides before spawning so they affect the spawned instances.
	return EPCGDataOverridePhase::PrepareData;
}

void FPCGSkinnedMeshSpawnerElement::AbortInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSkinnedMeshSpawnerElement::AbortInternal);
	// It is possible to Abort a ready task with no context yet
	if (!InContext)
	{
		return;
	}

	FPCGMeshSpawnerContextBase* Context = static_cast<FPCGMeshSpawnerContextBase*>(InContext);

	ReleaseTouchedResources(Context);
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

	// Overwrites whatever selector the settings came up with: the legacy selector is the authored data.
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
			*GetPathName(), *InstanceDataPackerType->GetName());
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
