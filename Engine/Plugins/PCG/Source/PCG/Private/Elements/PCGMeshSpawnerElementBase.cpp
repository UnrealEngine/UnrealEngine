// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMeshSpawnerElementBase.h"

#include "PCGCommon.h"
#include "PCGContext.h"
#include "PCGData.h"
#include "PCGGraphExecutionStateInterface.h"
#include "PCGManagedResource.h"
#include "PCGManagedComponent.h"
#include "PCGManagedISKMComponent.h"
#include "PCGManagedISMComponent.h"
#include "PCGManagedResourceContainer.h"
#include "PCGNode.h"
#include "Async/PCGAsyncLoadingContext.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGSpatialData.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "Graph/DataOverride/PCGDataOverride.h"
#include "Helpers/PCGActorHelpers.h"
#include "Helpers/PCGHelpers.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "MeshSelectors/PCGMeshSelectorStruct.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGMetadata.h"
#include "Utils/PCGLogErrors.h"
#include "Utils/PCGValueRange.h"

#include "GrassInstancedStaticMeshComponent.h"
#include "Animation/TransformProviderData.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Engine/SkinnedAsset.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/Class.h"

#if WITH_EDITOR
#include "ScopedTransaction.h"
#endif

#define LOCTEXT_NAMESPACE "PCGMeshSpawnerElementBase"

namespace PCGMeshSpawnerElementBase
{
	/**
	 * Mesh resource reuse (all this applies if CVarAllowMeshResourceReuse is enabled)
	 * 
	 * There are 3 ways a mesh spawner can do actual reuse:
	 * 1. Full Reuse: Dependencies Crc matches the last execution (all inputs, settings, etc) meaning we can reuse all our resources and skip most processing except for generating an output when needed.
	 * 2. Partial Reuse: 1-N input Crc matches the last execution in which case the resources from those inputs can be reused and the others generated.
	 * 3. Component Reuse: No inputs match but the settings/descriptor crc on the components match and so we can reuse the resource but its instances will be reset and rebuild.
	 * 
	 * Also of note: bAllowMergeDifferentDataInSameInstancedComponents is a setting that will allow different mesh spawners to output instances to the same components if those components share the same settings/descriptor crc.
	 * 
	 * When this 'bAllowMergeDifferentDataInSameInstancedComponents' is enabled and 2 or more mesh spawners do indeed share some resources then actual reusing of Component+Instances becomes impossible as we do not support cleaning up invalid instances.
	 * Ex: Spawner1 outputs instances to Component1 and Spawner2 also outputs instances to Component1, on the next execution Spawner1 inputs changed and doesn't need to output to Component1 anymore but Spawner2 still does. If we were to reuse Component1 as is
	 * then instances from the previous executon of Spawner1 would still be present in the result which is invalid.
	 * 
	 * So when a resource is used for more than one mesh spawner then we only allow option 3 which reuses the component but requires that all mesh spawners re-add their instances. This has a negative impact on performance but merging allows a great reduction on
	 * number of generated resources for large scale generations. We could eventually support "cleaning" up instances from previous generations to get the best of both worlds.
	 * 
	 * How do we make sure that 1 and 2 can be achieved?
	 * 
	 * 1. Full Reuse uses
	 *		- DependenciesCrc
	 *		- FPCGMeshSpawnerContextBase::UsedResources 
	 *		- UPCGManagedInstancedMeshComponent::CrcReuseCount
	 *		- UPCGManagedInstancedMeshComponent::Crc
	 * 
	 *		In FPCGMeshSpawnerElementBase::PrepareResourceReuse:
	 *		- Compute 'DependenciesCrc'.
	 *		- Iterate through all existing resources and accumulate all resources that have the same Crc.
	 *		- If the accumulated resource count is equal to each of the individual resource CrcReuseCount it means we can do a full reuse,
	 *			if the reuse count doesn't match it means one of our resources might have been used by another mesh spawner making full reuse impossible.
	 *      - Once we know we can do full reuse, we also push those resources into: UsedResources so we can update their CrcReuseCount at the end of execution and we also push
	 *			those resources into the DataCrcToUsedResources (per input) since we can conclude that if we can do full reuse than our resoures would also be valid for partial reuse.
	 *			The reason why we do this is that if the next execution makes full reuse impossible, we can still fallback on partial reuse as our resource will have been updated properly.
	 * 
	 * 2. Partial Reuse uses
	 *		- DataCrc (per input Crc)
	 *		- FPCGMeshSpawnerContextBase::DataCrcToUsedResources
	 *		- UPCGManagedInstancedMeshComponent::DataCrcReuseCount
	 *		- UPCGManagedInstancedMeshComponent::DataCrc
	 * 
	 *		In FPCGMeshSpawnerElementBase::PrepareInputResourceReuse: (if we failed doing full reuse)
	 *		- Iterate through inputs computing a per input DataCrc
	 *		- On each input iterate all existing resources and accumulate all resources that have the same DataCrc (and settings crc)
	 *		- If the accumulated resource count is equal to each of the individual resource DataCrcReuseCount it means we can do reuse for this input,
	 *			if the reuse count doesn't match it means one of our resources might have been used by another mesh spawner making partial reuse impossible.
	 *		- Once we know we can do partial reuse, we also push those resources into: DataCrcToUsedResources so we can update their DataCrcReuseCount at the end of execution and we also push
	 *			those resources into the UsedResources (full reuse) to update their CrcReuseCount and set the DependenciesCrc to make full reuse possible on next execution if nothing changes.
	 * 
	 *	This sums up the code that handles the reuse. If we are not reusing then it is important to still compute valid CrcReuseCount/DataCrcReuseCount/Crc/DataCrc for each execution of a mesh spawner so that reuse can happen
	 *  on subsequent executions.
	 * 
	 *  In FPCGMeshSpawnerElementBase::TrackResource is where we do this:
	 *		- This methods is responsible for setting the Crc (DependenciesCrc) on a resource.
	 *		- If that resource already has a Crc that differs from our current DependenciesCrc it means that another mesh spawner used this resource in which case we set UsedResources.bMergedResources = true.
	 *		- We also update that resource's Crc by combining both Crcs so that no matches can happen anymore on this resource.
	 *		- That flag will be read later one to impact the CrcReuseCount of that resource.
	 *		- We also add that resource to the UsedResource so that in the end we have a list of all the resources needed for a full reuse.
	 *		- This method also sets the DataCrc (per input) and adds that resource to the DataCrcToUsedResources map using the DataCrc as a key.
	 *		- If that resource already has a DataCrc it means that another mesh spawner used this resource in which case we set the bMergedResources to true for its previous DataCrc and the new DataCrc.
	 *		- This is subtil but it allows flagging other resources assigned to the same input at the end of execution so that they also can't be reused.
	 *		- We also add that resource to the DataCrcToUsedResources using the new DataCrc as the key.
	 * 
	 *	At this point either through FPCGMeshSpawnerElementBase::PrepareResourceReuse or FPCGMeshSpawnerElementBase::TrackResource, we've gathered and updated resources for reuse.
	 *  
	 *	The last step is at the end of execution in FPCGMeshSpawnerElementBase::FinalizeResourceReuse where we are going to go through both UsedResources and DataCrcToUsedResources and based on the bMergedResources flag for each
	 *  set of resources, are going to set the CrcReuseCount or DataCrcReuseCount to INDEX_NONE if that set has bMergedResources = true or to the actual number of resources if bMergedResources = false.
	 * 
	 *  In the case 'bAllowMergeDifferentDataInSameInstancedComponents' is false we set DataCrc in the component builder parameters so that we don't reuse an existing resource
	 *  with the same settings crc.
	 */
	static TAutoConsoleVariable<bool> CVarAllowMeshResourceReuse(
		TEXT("pcg.MeshSpawner.AllowReuse"),
		true,
		TEXT("Controls whether instanced mesh resources can be reused and skipped when re-executing"));

	static FAutoConsoleVariableDeprecated CVarAllowISMReuseDeprecated(
		TEXT("pcg.ISM.AllowReuse"),
		TEXT("pcg.MeshSpawner.AllowReuse"),
		TEXT("6.0"),
		EShadowCVarBehavior::Warn);
};

FPCGContext* FPCGMeshSpawnerElementBase::CreateContext()
{
	return new FPCGMeshSpawnerContextBase();
}

bool FPCGMeshSpawnerElementBase::PrepareDataInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSpawnerElementBase::PrepareDataInternal);
	FPCGMeshSpawnerContextBase* Context = static_cast<FPCGMeshSpawnerContextBase*>(InContext);
	const UPCGMeshSpawnerSettingsBase* Settings = Context->GetInputSettings<UPCGMeshSpawnerSettingsBase>();
	check(Settings);

	if (!Settings->GetMeshSelector())
	{
		PCGE_LOG(Error, GraphAndLog, LOCTEXT("InvalidMeshSelectorInstance", "No mesh selector is set on the Mesh Spawner"));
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

	while (Context->CurrentInputIndex < Inputs.Num())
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

			AActor* TargetActor = GetTargetActor(Context);
			UObject* TargetEntity = GetTargetEntity(Context);
			if (!TargetActor && !TargetEntity)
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
				InstanceListData.TargetEntity = TargetEntity;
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

		// TODO: If we know we reuse the mesh components, we should not run the Selection, as it can be pretty costly.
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
			if (!Context->bAnimSelectionExtracted)
			{
				const UScriptStruct* DescriptorStruct = Settings->GetMeshDescriptorWrapperStruct();
				if (DescriptorStruct && DescriptorStruct->IsChildOf(FPCGSkinnedMeshDescriptorWrapper::StaticStruct()))
				{
					ExtractAnimationSequenceIndices(Context);
					Context->bAnimSelectionExtracted = true;

					if (Context->ShouldStop())
					{
						return false;
					}
				}
			}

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
		TArray<FSoftObjectPath> DescriptorAssets;
		for (const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceData : Context->MeshInstancesData)
		{
			for (const FPCGMeshInstanceList& MeshInstanceList : InstanceData.MeshInstances)
			{
				const FPCGMeshDescriptorWrapperBase* DescriptorWrapper = MeshInstanceList.DescriptorWrapper.GetPtr();
				if (!DescriptorWrapper)
				{
					continue;
				}

				DescriptorAssets.Reset();
				DescriptorWrapper->GetAssetsToLoad(DescriptorAssets);
				for (const FSoftObjectPath& AssetPath : DescriptorAssets)
				{
					ObjectsToLoad.AddUnique(AssetPath);
				}
			}
		}

		return AsyncLoadingContext->RequestResourceLoad(Context, MoveTemp(ObjectsToLoad), /*bAsynchronous=*/true);
	}

	return true;
}

bool FPCGMeshSpawnerElementBase::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSpawnerElementBase::Execute);
	FPCGMeshSpawnerContextBase* Context = static_cast<FPCGMeshSpawnerContextBase*>(InContext);
	const UPCGMeshSpawnerSettingsBase* Settings = Context->GetInputSettings<UPCGMeshSpawnerSettingsBase>();
	check(Settings && !Settings->ShouldExecuteOnGPU());

#if WITH_EDITOR
	FScopedTransaction Transaction(LOCTEXT("AddMeshInstances", "Adding mesh components and instances from PCG"), Context->ExecutionSource.Get() && Context->ExecutionSource->GetExecutionState().UseTransactions());
#endif

	while (!Context->MeshInstancesData.IsEmpty())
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
				SpawnMeshInstances(Context, InstanceList, MeshInstance, PackedCustomData);
				ApplyMeshBoundsToOutputPoints(Context, MeshInstance.DescriptorWrapper.Get<FPCGMeshDescriptorWrapperBase>());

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

		if (AActor* TargetActor = GetTargetActor(Context))
		{
			for (UFunction* Function : PCGHelpers::FindUserFunctions(TargetActor->GetClass(), Settings->PostProcessFunctionNames, { UPCGFunctionPrototypes::GetPrototypeWithNoParams() }, Context))
			{
				TargetActor->ProcessEvent(Function, nullptr);
			}
		}
	}

	return bFinishedExecution;
}

bool FPCGMeshSpawnerElementBase::CanExecuteOnlyOnMainThread(FPCGContext* Context) const
{
	// PrepareData can call UPCGManagedComponent::MarkAsReused which registers the mesh component, which can go into Chaos code that asserts if not on main thread.
	// TODO: We can likely re-enable multi-threading for PrepareData if we move the call to MarkAsReused to Execute. There should hopefully not be
	// wider contention on resources resources are not shared across nodes and are also per-component.
	return !Context || Context->CurrentPhase == EPCGExecutionPhase::Execute || Context->CurrentPhase == EPCGExecutionPhase::PrepareData;
}

EPCGDataOverridePhase FPCGMeshSpawnerElementBase::GetDataOverridePhase() const
{
	return EPCGDataOverridePhase::PrepareData;
}

AActor* FPCGMeshSpawnerElementBase::GetTargetActor(FPCGMeshSpawnerContextBase* Context) const
{
	const UPCGMeshSpawnerSettingsBase* Settings = Context->GetInputSettings<UPCGMeshSpawnerSettingsBase>();
	check(Settings);

	AActor* SettingsTargetActor = Settings->GetTargetActor();
	return SettingsTargetActor ? SettingsTargetActor : Context->GetTypedExecutionTarget<AActor>();
}

void FPCGMeshSpawnerElementBase::AbortInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSpawnerElementBase::AbortInternal);
	// It is possible to Abort a ready task with no context yet
	if (!InContext)
	{
		return;
	}

	FPCGMeshSpawnerContextBase* Context = static_cast<FPCGMeshSpawnerContextBase*>(InContext);

	ReleaseTouchedResources(Context);
}

void FPCGMeshSpawnerElementBase::ExtractAnimationSequenceIndices(FPCGMeshSpawnerContextBase* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSpawnerElementBase::ExtractAnimationSequenceIndices);

	const UPCGMeshSpawnerSettingsBase* Settings = Context->GetInputSettings<UPCGMeshSpawnerSettingsBase>();
	check(Settings);
	const UPCGBasePointData* PointData = Context->CurrentPointData;
	TArray<FPCGMeshInstanceList>& MeshInstances = Context->MeshInstancesData.Last().MeshInstances;

	if (!PointData || !PointData->Metadata || MeshInstances.IsEmpty())
	{
		return;
	}

	const FPCGAttributePropertyInputSelector SequenceSelector = Settings->SequenceIndexAttribute.CopyAndFixLast(PointData);
	const FName SequenceAttributeName = SequenceSelector.GetAttributeName();

	if (SequenceAttributeName == NAME_None || !PointData->Metadata->HasAttribute(SequenceAttributeName))
	{
		return;
	}

	TArray<int32> PointSequenceIndices;
	if (!PCGAttributeAccessorHelpers::ExtractAllValues(PointData, SequenceSelector, PointSequenceIndices, Context) || PointSequenceIndices.IsEmpty())
	{
		return;
	}

	for (FPCGMeshInstanceList& InstanceList : MeshInstances)
	{
		// Instances record the point they came from, so the value is scattered rather than copied straight across.
		InstanceList.AnimationIndices.Reset(InstanceList.InstancesIndices.Num());

		for (int32 PointIndex : InstanceList.InstancesIndices)
		{
			InstanceList.AnimationIndices.Emplace(PointSequenceIndices.IsValidIndex(PointIndex) ? PointSequenceIndices[PointIndex] : INDEX_NONE);
		}
	}
}

void FPCGMeshSpawnerElementBase::SpawnMeshInstances(FPCGMeshSpawnerContextBase* Context, const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData, const FPCGMeshInstanceList& InstanceList, const FPCGPackedCustomData* InPackedCustomData) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSpawnerElementBase::SpawnMeshInstances);

	if (InstanceList.Instances.IsEmpty() || !IsDescriptorValid(Context, InstanceList))
	{
		return;
	}

	const FPCGMeshDescriptorWrapperBase& Descriptor = InstanceList.DescriptorWrapper.Get<FPCGMeshDescriptorWrapperBase>();
	const TSoftObjectPtr<UObject> Mesh = Descriptor.GetMesh();

	// PrepareData normally loads this asynchronously. Reused resources still need the mesh for output bounds.
	UObject* LoadedMesh = Mesh.LoadSynchronous();
	if (!LoadedMesh)
	{
		if (Mesh.IsLoaded())
		{
			PCGE_LOG(Error, GraphAndLog, FText::Format(LOCTEXT("MeshLoadFailed", "Unable to load mesh '{0}'"), FText::FromString(Mesh.ToString())));
		}
		return;
	}

	if (InstanceListData.bSkippedDueToReuse)
	{
		return;
	}

	for (const TSoftObjectPtr<UMaterialInterface>& OverrideMaterial : Descriptor.GetOverrideMaterials())
	{
		if (!OverrideMaterial.IsNull() && !OverrideMaterial.LoadSynchronous())
		{
			PCGE_LOG(Error, GraphAndLog, FText::Format(LOCTEXT("OverrideMaterialLoadFailed", "Unable to load override material '{0}'"), FText::FromString(OverrideMaterial.ToString())));
			return;
		}
	}

	if (!ensure(InPackedCustomData) || !ensure(Context->ExecutionSource.Get()))
	{
		return;
	}

	UPCGManagedInstancedMeshComponent* ManagedResource = GetOrCreateManagedComponent(Context, InstanceListData, InstanceList, *InPackedCustomData);
	if (!ManagedResource)
	{
		return;
	}

	TrackResource(Context, ManagedResource, InstanceListData.DataCrc);
	AddMeshInstances(Context, ManagedResource, InstanceList, *InPackedCustomData);

	PCGE_LOG(Verbose, LogOnly, FText::Format(LOCTEXT("GenerationInfo", "Added {0} instances of '{1}' on actor '{2}'"),
		InstanceList.Instances.Num(), FText::FromName(LoadedMesh->GetFName()), FText::FromName(InstanceListData.TargetActor->GetFName())));
}

void FPCGMeshSpawnerElementBase::ApplyMeshBoundsToOutputPoints(FPCGMeshSpawnerContextBase* Context, const FPCGMeshDescriptorWrapperBase& DescriptorWrapper) const
{
	const UPCGMeshSpawnerSettingsBase* Settings = Context->GetInputSettings<UPCGMeshSpawnerSettingsBase>();
	check(Settings);

	const TSoftObjectPtr<UObject> Mesh = DescriptorWrapper.GetMesh();
	if (!Settings->bApplyMeshBoundsToPoints || !Mesh.IsLoaded())
	{
		return;
	}

	TMap<UPCGBasePointData*, TArray<int32>>* OutPointDataToPointIndex = Context->MeshToOutPoints.Find(Mesh);
	if (!OutPointDataToPointIndex)
	{
		return;
	}

	// A loaded asset that is not of the descriptor's mesh class has no bounds to give.
	const FBox Bounds = DescriptorWrapper.GetMeshBounds();
	if (!Bounds.IsValid)
	{
		return;
	}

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

void FPCGMeshSpawnerElementBase::ApplyMeshBoundsToOutputPoints(FPCGMeshSpawnerContextBase* Context) const
{
	if (Context->MeshToOutPoints.IsEmpty())
	{
		return;
	}

	// The output points are recorded per mesh, and several instance lists can spawn the same mesh.
	TSet<TSoftObjectPtr<UObject>> AppliedMeshes;
	for (const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData : Context->MeshInstancesData)
	{
		for (const FPCGMeshInstanceList& InstanceList : InstanceListData.MeshInstances)
		{
			const FPCGMeshDescriptorWrapperBase* DescriptorWrapper = InstanceList.DescriptorWrapper.GetPtr<FPCGMeshDescriptorWrapperBase>();
			if (!DescriptorWrapper)
			{
				continue;
			}

			bool bAlreadyApplied = false;
			AppliedMeshes.Add(DescriptorWrapper->GetMesh(), &bAlreadyApplied);
			if (!bAlreadyApplied)
			{
				ApplyMeshBoundsToOutputPoints(Context, *DescriptorWrapper);
			}
		}
	}
}

template<typename TBuilderParams>
void FPCGMeshSpawnerElementBase::InitializeComponentBuilderParams(FPCGMeshSpawnerContextBase* Context, const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData, const FPCGMeshInstanceList& InstanceList, const FPCGPackedCustomData& PackedCustomData, TBuilderParams& OutParams) const
{
	OutParams.NumCustomDataFloats = PackedCustomData.NumCustomDataFloats;
	OutParams.CustomPrimitiveData = MakeConstArrayView(InstanceList.CustomPrimitiveData);

	// Components must follow the mobility of the actor they attach to.
	if (const USceneComponent* SceneComponent = InstanceListData.TargetActor->GetRootComponent())
	{
		OutParams.Descriptor.Mobility = SceneComponent->Mobility;
	}

	const UPCGMeshSpawnerSettingsBase* Settings = Context->GetInputSettings<UPCGMeshSpawnerSettingsBase>();
	check(Settings);
	OutParams.SettingsCrc = Settings->GetSettingsCrc();
	ensure(OutParams.SettingsCrc.IsValid());

	if (!Settings->bAllowMergeDifferentDataInSameInstancedComponents)
	{
		OutParams.DataCrc = InstanceListData.DataCrc;
	}

	// Descriptor equality excludes PCG tags, so the settings identity must distinguish components with different tags.
	if (OutParams.Descriptor.HasTags())
	{
		const uint32 TagsArrayHash = OutParams.Descriptor.ComponentTags.IsEmpty() ? 1 : GetTypeHash(OutParams.Descriptor.ComponentTags);
		const uint32 AdditionalTagsHash = OutParams.Descriptor.AdditionalCommaSeparatedTags.IsEmpty() ? 1 : GetTypeHash(OutParams.Descriptor.AdditionalCommaSeparatedTags);
		OutParams.SettingsCrc.Combine(HashCombine(TagsArrayHash, AdditionalTagsHash));
	}
}

UPCGManagedInstancedMeshComponent* FPCGMeshSpawnerElementBase::GetOrCreateManagedComponent(FPCGMeshSpawnerContextBase* Context, const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData, const FPCGMeshInstanceList& InstanceList, const FPCGPackedCustomData& PackedCustomData) const
{
	// @todo_pcg: GetOrCreateManagedComponent could be a virtual on the descriptor instead of hard coding a branch on the descriptor here.

	if (const FPCGStaticMeshDescriptorWrapper* StaticDescriptor = InstanceList.DescriptorWrapper.GetPtr<FPCGStaticMeshDescriptorWrapper>())
	{
		FPCGISMComponentBuilderParams Params;
		Params.Descriptor = StaticDescriptor->Descriptor;
		InitializeComponentBuilderParams(Context, InstanceListData, InstanceList, PackedCustomData, Params);

		const UPCGStaticMeshSpawnerSettings* Settings = Context->GetInputSettings<UPCGStaticMeshSpawnerSettings>();
		check(Settings);
		Params.bAllowDescriptorChanges = Settings->bAllowDescriptorChanges;

		UPCGManagedISMComponent* MISMC = UPCGActorHelpers::GetOrCreateManagedISMC(InstanceListData.TargetActor, Context->ExecutionSource.Get(), Params, Context);
		if (!MISMC)
		{
			return nullptr;
		}
		ensure(Settings->bAllowMergeDifferentDataInSameInstancedComponents || !MISMC->GetDataCrc().IsValid() && MISMC->GetComponent() && MISMC->GetComponent()->GetNumInstances() == 0);
		return MISMC;
	}
	else if (const FPCGSkinnedMeshDescriptorWrapper* SkinnedDescriptor = InstanceList.DescriptorWrapper.GetPtr<FPCGSkinnedMeshDescriptorWrapper>())
	{
		FPCGSkinnedMeshComponentBuilderParams Params;
		Params.Descriptor = SkinnedDescriptor->Descriptor;
		InitializeComponentBuilderParams(Context, InstanceListData, InstanceList, PackedCustomData, Params);

		UPCGManagedISKMComponent* MISKMC = UPCGActorHelpers::GetOrCreateManagedABMC(InstanceListData.TargetActor, Context->ExecutionSource.Get(), Params, Context);
		return MISKMC;
	}

	checkNoEntry();
	return nullptr;
}

bool FPCGMeshSpawnerElementBase::IsDescriptorValid(FPCGMeshSpawnerContextBase* Context, const FPCGMeshInstanceList& InstanceList) const
{
	if (const FPCGStaticMeshDescriptorWrapper* StaticDescriptor = InstanceList.DescriptorWrapper.GetPtr<FPCGStaticMeshDescriptorWrapper>())
	{
		const FPCGSoftISMComponentDescriptor& Descriptor = StaticDescriptor->Descriptor;
		if (Descriptor.ComponentClass && Descriptor.ComponentClass->IsChildOf<UGrassInstancedStaticMeshComponent>())
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("NoSupportForGrassComponent", "Grass Instanced Static Mesh Component are not meant to be used outside of the landscape grass system, and are not supported by PCG."), Context);
			return false;
		}
	}

	return true;
}

void FPCGMeshSpawnerElementBase::AddMeshInstances(FPCGMeshSpawnerContextBase* Context, UPCGManagedInstancedMeshComponent* ManagedResource, const FPCGMeshInstanceList& InstanceList, const FPCGPackedCustomData& PackedCustomData) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSpawnerElementBase::AddMeshInstances);
	const int32 NewInstanceCount = InstanceList.Instances.Num();
	const int32 NumCustomDataFloats = PackedCustomData.NumCustomDataFloats;

	if (UPCGManagedISMComponent* ISMResource = Cast<UPCGManagedISMComponent>(ManagedResource))
	{
		UInstancedStaticMeshComponent* ISMC = ISMResource->GetComponent();
		check(ISMC);

		const int32 PreExistingInstanceCount = ISMC->GetInstanceCount();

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
	}
	else if (UPCGManagedISKMComponent* ISKMResource = Cast<UPCGManagedISKMComponent>(ManagedResource))
	{
		const FPCGSoftSkinnedMeshComponentDescriptor& Descriptor = InstanceList.GetDescriptor<FPCGSkinnedMeshDescriptorWrapper>();
		UInstancedSkinnedMeshComponent* ISKMC = ISKMResource->GetComponent();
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
	}
	else
	{
		checkNoEntry();
	}
}

UClass* FPCGMeshSpawnerElementBase::GetManagedResourceClass(const UPCGMeshSpawnerSettingsBase* Settings) const
{
	const UScriptStruct* DescriptorStruct = Settings->GetMeshDescriptorWrapperStruct();
	if (DescriptorStruct && DescriptorStruct->IsChildOf(FPCGStaticMeshDescriptorWrapper::StaticStruct()))
	{
		return UPCGManagedISMComponent::StaticClass();
	}
	else if (DescriptorStruct && DescriptorStruct->IsChildOf(FPCGSkinnedMeshDescriptorWrapper::StaticStruct()))
	{
		return UPCGManagedISKMComponent::StaticClass();
	}

	return nullptr;
}

void FPCGMeshSpawnerElementBase::PrepareResourceReuse(FPCGMeshSpawnerContextBase* Context) const
{
	const UPCGMeshSpawnerSettingsBase* Settings = Context->GetInputSettings<UPCGMeshSpawnerSettingsBase>();
	check(Settings);
	FPCGManagedResourceContainerHelper ManagedResourcesContainerHelper(Context->ExecutionSource.Get());
	UClass* ResourceClass = GetManagedResourceClass(Settings);

	// Check if we can reuse existing resources on an "all-or-nothing" basis
	bool& bSkippedDueToReuse = Context->bSkippedDueToReuse;

	if (!Context->bReuseCheckDone && ResourceClass && PCGMeshSpawnerElementBase::CVarAllowMeshResourceReuse.GetValueOnAnyThread() && ManagedResourcesContainerHelper.IsValid())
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
		
		if (Context->DependenciesCrc.IsValid())
		{
			int32 CrcReuseCount = 0;
			TArray<UPCGManagedInstancedMeshComponent*> MatchingResources;
			ManagedResourcesContainerHelper.ForEachManagedResource([&MatchingResources, &Context, Settings, &CrcReuseCount, ResourceClass](UPCGManagedResource* InResource)
			{
				if (UPCGManagedInstancedMeshComponent* Resource = Cast<UPCGManagedInstancedMeshComponent>(InResource); Resource && Resource->IsA(ResourceClass))
				{
					if (Resource->GetCrc().IsValid() && Resource->GetCrc() == Context->DependenciesCrc && Resource->GetCrcReuseCount() != INDEX_NONE)
					{
						if (ensure(CrcReuseCount == 0 || CrcReuseCount == Resource->GetCrcReuseCount()))
						{
							CrcReuseCount = Resource->GetCrcReuseCount();
							MatchingResources.Add(Resource);
						}
					}
				}
			});

			if (CrcReuseCount > 0 && CrcReuseCount == MatchingResources.Num())
			{
				for (UPCGManagedInstancedMeshComponent* ManagedResource : MatchingResources)
				{
					if (!ManagedResource->IsMarkedUnused() && Settings->bWarnOnIdenticalSpawn)
					{
						// TODO: Revisit if the stack is added to the managed components at creation
						PCGLog::LogWarningOnGraph(LOCTEXT("IdenticalInstancedMeshSpawn", "Identical instanced mesh component spawn occurred. It may be beneficial to re-check graph logic for identical spawn conditions (same mesh descriptor at same location, etc) or repeated nodes."), Context);
					}

					ManagedResource->MarkAsReused();
					Context->UsedResources.Resources.Add(ManagedResource);

					if (ensure(ManagedResource->GetDataCrc().IsValid()))
					{
						Context->DataCrcToUsedResources.FindOrAdd(ManagedResource->GetDataCrc().GetValue()).Resources.Add(ManagedResource);
					}
				}
				bSkippedDueToReuse = true;
			}
		}

		Context->bReuseCheckDone = true;
	}
}

FPCGCrc FPCGMeshSpawnerElementBase::PrepareInputResourceReuse(FPCGMeshSpawnerContextBase* Context, const FPCGTaggedData& Input, const FPCGTaggedData* PrimitiveTableInput) const
{
	const UPCGMeshSpawnerSettingsBase* Settings = Context->GetInputSettings<UPCGMeshSpawnerSettingsBase>();
	check(Settings);
	FPCGManagedResourceContainerHelper ManagedResourcesContainerHelper(Context->ExecutionSource.Get());
	UClass* ResourceClass = GetManagedResourceClass(Settings);

	bool& bSkippedDueToReuse = Context->bSkippedDueToReuse;

	// Prior to selection, if we have managed instanced mesh resources that have the same settings crc & the same data crc,
	// We can skip the selection here, unless we need to output the data (again, could/should be cached instead).
	FPCGCrc DataCrc;
	if(!bSkippedDueToReuse && ResourceClass && PCGMeshSpawnerElementBase::CVarAllowMeshResourceReuse.GetValueOnAnyThread() && ManagedResourcesContainerHelper.IsValid())
	{
		ensure(Context->DependenciesCrc.IsValid()); // should have been done earlier

		const FPCGCrc SettingsCrc = Settings->GetSettingsCrc();
		ensure(SettingsCrc.IsValid());

		// Compute this specific data crc as-if it were alone
		{
			FPCGDataCollection SubCollection;
			SubCollection.TaggedData.Add(Input);
			if (PrimitiveTableInput)
			{
				SubCollection.TaggedData.Add(*PrimitiveTableInput);
			}

			SubCollection.ComputeCrcs(ShouldComputeFullOutputDataCrc(Context));

			GetDependenciesCrc(FPCGGetDependenciesCrcParams(&SubCollection, Settings, Context->ExecutionSource.Get()), DataCrc);
		}

		int32 DataCrcReuseCount = 0;
		TArray<UPCGManagedInstancedMeshComponent*> MatchingResources;
		ManagedResourcesContainerHelper.ForEachManagedResource([&MatchingResources, &SettingsCrc, &DataCrc, &Context, &DataCrcReuseCount, ResourceClass](UPCGManagedResource* InResource)
		{
			if (UPCGManagedInstancedMeshComponent* Resource = Cast<UPCGManagedInstancedMeshComponent>(InResource); Resource && Resource->IsA(ResourceClass))
			{
				// All inputs are reused so just make sure to track per data crcs used resources and update data crcs
				// TODO: Account for descriptor tags in partial reuse. Both spawners combine them into the stored SettingsCrc, so tagged resources fail this comparison.
				if (Resource->GetSettingsCrc().IsValid() && Resource->GetSettingsCrc() == SettingsCrc &&
					Resource->GetDataCrc().IsValid() && Resource->GetDataCrc() == DataCrc &&
					Resource->GetDataCrcReuseCount() != INDEX_NONE)
				{
					if (ensure(DataCrcReuseCount == 0 || DataCrcReuseCount == Resource->GetDataCrcReuseCount()))
					{
						DataCrcReuseCount = Resource->GetDataCrcReuseCount();
						MatchingResources.Add(Resource);
					}
				}
			}
		});

		if (DataCrcReuseCount > 0 && MatchingResources.Num() == DataCrcReuseCount)
		{
			for (UPCGManagedInstancedMeshComponent* ManagedResource : MatchingResources)
			{
				if (!ManagedResource->IsMarkedUnused() && Settings->bWarnOnIdenticalSpawn)
				{
					// TODO: Revisit if the stack is added to the managed components at creation
					PCGLog::LogWarningOnGraph(LOCTEXT("IdenticalInstancedMeshSpawn", "Identical instanced mesh component spawn occurred. It may be beneficial to re-check graph logic for identical spawn conditions (same mesh descriptor at same location, etc) or repeated nodes."), Context);
				}

				ManagedResource->MarkAsReused();

				// Update global crc, otherwise these resources wouldn't get picked up in a subsequent update
				ManagedResource->SetCrc(Context->DependenciesCrc);

				Context->DataCrcToUsedResources.FindOrAdd(DataCrc.GetValue()).Resources.Emplace(ManagedResource);
				Context->UsedResources.Resources.Add(ManagedResource);
			}

			Context->bCurrentDataSkippedDueToReuse = true;
		}
	}

	return DataCrc;
}

void FPCGMeshSpawnerElementBase::TrackResource(FPCGMeshSpawnerContextBase* Context, UPCGManagedInstancedMeshComponent* ManagedResource, const FPCGCrc& DataCrc) const
{
	// When spawning from different inputs, the dependencies crc will be the same on the same spawner but across multiple spawners it will change and needs
	// to be updated to disable full reuse across multiple spawners.
	if (ManagedResource->GetCrc().IsValid() && ManagedResource->GetCrc() != Context->DependenciesCrc)
	{
		FPCGCrc UpdatedCrc = ManagedResource->GetCrc();
		UpdatedCrc.Combine(Context->DependenciesCrc);
		ManagedResource->SetCrc(UpdatedCrc);
		Context->UsedResources.bMergedResources = true;
	}
	else
	{
		ManagedResource->SetCrc(Context->DependenciesCrc);
	}

	// Combine input CRCs to prevent partial reuse of a component populated by multiple inputs.
	if (ManagedResource->GetDataCrc().IsValid())
	{
		FPCGCrc CurrentDataCrc = ManagedResource->GetDataCrc();

		// This means we have different inputs sharing the same instanced mesh component in which case we can't do partial reuse (on both inputs, previous crc and current crc)
		Context->DataCrcToUsedResources.FindOrAdd(CurrentDataCrc.GetValue()).bMergedResources = true;
		Context->DataCrcToUsedResources.FindOrAdd(DataCrc.GetValue()).bMergedResources = true;

		CurrentDataCrc.Combine(DataCrc);
		ManagedResource->SetDataCrc(CurrentDataCrc);
	}
	else
	{
		ManagedResource->SetDataCrc(DataCrc);
	}

	Context->DataCrcToUsedResources.FindOrAdd(DataCrc.GetValue()).Resources.Emplace(ManagedResource);
	Context->UsedResources.Resources.Emplace(ManagedResource);

	// Keep track of all touched resources in the context, because if the execution is cancelled during the mesh spawner execution
	// we cannot easily guarantee that the state (esp. vs CRCs) is going to be entirely valid
	Context->TouchedResources.Emplace(ManagedResource);
}

void FPCGMeshSpawnerElementBase::FinalizeResourceReuse(FPCGMeshSpawnerContextBase* Context) const
{
	// We finished executing, make sure to add information needed to compare against full reuse
	const int32 CrcReuseCount = Context->UsedResources.bMergedResources ? INDEX_NONE : Context->UsedResources.Resources.Num();

	for (TWeakObjectPtr<UPCGManagedInstancedMeshComponent> WeakManagedResource : Context->UsedResources.Resources)
	{
		if (UPCGManagedInstancedMeshComponent* ManagedResource = WeakManagedResource.Get())
		{
			ManagedResource->SetCrcReuseCount(CrcReuseCount);
		}
	}

	// We finished executing, make sure to add information needed to compare against per input reuse
	for (auto& [DataCrc, UsedResources] : Context->DataCrcToUsedResources)
	{
		const int32 DataCrcReuseCount = UsedResources.bMergedResources ? INDEX_NONE : UsedResources.Resources.Num();

		for (TWeakObjectPtr<UPCGManagedInstancedMeshComponent> WeakManagedResource : UsedResources.Resources)
		{
			if (UPCGManagedInstancedMeshComponent* ManagedResource = WeakManagedResource.Get())
			{
				ManagedResource->SetDataCrcReuseCount(DataCrcReuseCount);
			}
		}
	}
}

void FPCGMeshSpawnerElementBase::ReleaseTouchedResources(FPCGMeshSpawnerContextBase* Context) const
{
	// Any resources we've touched during the execution of this node can potentially be in a "not-quite complete state" especially if we have multiple sources of data writing to the same instanced mesh component.
	// In this case, we're aiming to mark the resources as "Unused" so they are picked up to be removed during the component's OnProcessGraphAborted, which is why we call Release here.
	for (TWeakObjectPtr<UPCGManagedInstancedMeshComponent> ManagedResource : Context->TouchedResources)
	{
		if(ManagedResource.IsValid())
		{
			TSet<TSoftObjectPtr<AActor>> Dummy;
			ManagedResource->Release(/*bHardRelease=*/false, Dummy);
		}
	}
}

#undef LOCTEXT_NAMESPACE
