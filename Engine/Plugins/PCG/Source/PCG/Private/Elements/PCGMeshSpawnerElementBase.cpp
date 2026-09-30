// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGMeshSpawnerElementBase.h"

#include "PCGData.h"
#include "PCGElement.h"
#include "PCGManagedResource.h"
#include "PCGManagedResourceContainer.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "Utils/PCGLogErrors.h"

#include "HAL/IConsoleManager.h"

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

void FPCGMeshSpawnerElementBase::PrepareResourceReuse(FPCGMeshSpawnerContextBase* Context) const
{
	const UPCGMeshSpawnerSettingsBase* Settings = Context->GetInputSettings<UPCGMeshSpawnerSettingsBase>();
	check(Settings);
	FPCGManagedResourceContainerHelper ManagedResourcesContainerHelper(Context->ExecutionSource.Get());
	UClass* ResourceClass = GetManagedResourceClass();

	// Check if we can reuse existing resources on an "all-or-nothing" basis
	bool& bSkippedDueToReuse = Context->bSkippedDueToReuse;

	if (!Context->bReuseCheckDone && PCGMeshSpawnerElementBase::CVarAllowMeshResourceReuse.GetValueOnAnyThread() && ManagedResourcesContainerHelper.IsValid())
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
	UClass* ResourceClass = GetManagedResourceClass();

	bool& bSkippedDueToReuse = Context->bSkippedDueToReuse;

	// Prior to selection, if we have managed instanced mesh resources that have the same settings crc & the same data crc,
	// We can skip the selection here, unless we need to output the data (again, could/should be cached instead).
	FPCGCrc DataCrc;
	if(!bSkippedDueToReuse && PCGMeshSpawnerElementBase::CVarAllowMeshResourceReuse.GetValueOnAnyThread() && ManagedResourcesContainerHelper.IsValid())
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
