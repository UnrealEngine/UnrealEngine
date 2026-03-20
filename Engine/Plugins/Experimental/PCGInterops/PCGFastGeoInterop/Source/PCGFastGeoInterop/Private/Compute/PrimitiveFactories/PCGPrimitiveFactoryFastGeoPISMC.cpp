// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryFastGeoPISMC.h"

#include "Components/PCGManagedFastGeoContainer.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGModule.h"

#include "FastGeoStreamingModule.h"
#include "PrimitiveSceneInfo.h"
#include "Components/PCGProceduralISMComponentDescriptor.h"
#include "Compute/PCGComputeCommon.h"
#include "Engine/World.h"

bool FPCGPrimitiveFactoryFastGeoPISMC::IsRenderStateCreated() const
{
	if (Components.IsEmpty())
	{
		return true;
	}

	// Use first component to get to container.
	FFastGeoComponent* Component = Components[0].Get();
	UFastGeoContainer* Container = Component ? Component->GetOwnerContainer() : nullptr;

	if (!Container)
	{
		return true;
	}

	if (Container->HasAnyPendingTasks())
	{
		Container->Tick();

		if (Container->HasAnyPendingTasks())
		{
			return false;
		}
	}

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < GetNumPrimitives(); ++PrimitiveIndex)
	{
		FPrimitiveSceneProxy* SceneProxy = GetSceneProxy(PrimitiveIndex);
		if (!SceneProxy || !SceneProxy->GetPrimitiveSceneInfo() || SceneProxy->GetPrimitiveSceneInfo()->GetInstanceSceneDataOffset() == -1)
		{
			return false;
		}
	}

	return true;
}

FPrimitiveSceneProxy* FPCGPrimitiveFactoryFastGeoPISMC::GetSceneProxy(int32 InPrimitiveIndex) const
{
	if (ensure(Components.IsValidIndex(InPrimitiveIndex)) && Components[InPrimitiveIndex].Get())
	{
		return static_cast<FFastGeoPrimitiveComponent*>(Components[InPrimitiveIndex].Get())->GetSceneProxy();
	}
	else
	{
		return nullptr;
	}
}

int32 FPCGPrimitiveFactoryFastGeoPISMC::GetNumInstances(int32 InPrimitiveIndex, int32 InCellID) const
{
	if (ensure(PrimitiveInfos.IsValidIndex(InPrimitiveIndex)))
	{
		for (const FPCGInstanceRange& PrimitiveInfo : PrimitiveInfos[InPrimitiveIndex].InstanceRanges)
		{
			if (PrimitiveInfo.GetCellID() == InCellID)
			{
				return PrimitiveInfo.GetNumInstances();
			}
		}
	}

	return 0;
}

int32 FPCGPrimitiveFactoryFastGeoPISMC::GetNumInstancesTotal(int32 InPrimitiveIndex) const
{
	int32 NumInstances = 0;

	if (ensure(PrimitiveInfos.IsValidIndex(InPrimitiveIndex)))
	{
		for (const FPCGInstanceRange& PrimitiveInfo : PrimitiveInfos[InPrimitiveIndex].InstanceRanges)
		{
			NumInstances += PrimitiveInfo.GetNumInstances();
		}
	}

	return NumInstances;
}

void FPCGPrimitiveFactoryFastGeoPISMC::Initialize(FParameters&& InParameters)
{
	PrimitiveInfos = MoveTemp(InParameters.PrimitiveInfos);
	CustomPrimitiveData = MoveTemp(InParameters.CustomPrimitiveData);
}

bool FPCGPrimitiveFactoryFastGeoPISMC::Create(FPCGContext* InContext)
{
	if (!FFastGeoStreamingModule::IsFastGeoEnabled())
	{
		UE_LOG(LogPCG, Warning, TEXT("FPCGPrimitiveFactoryFastGeoPISMC: FastGeoStreaming plugin is not enabled, no primitives will be spawned."));
		return true;
	}

	IPCGGraphExecutionSource* ExecutionSource = InContext->ExecutionSource.Get();
	if (!ExecutionSource)
	{
		return true;
	}

	UWorld* World = ExecutionSource->GetExecutionState().GetWorld();

#if WITH_EDITOR
	AActor* HitProxyTargetActor = ExecutionSource->GetExecutionState().GetTypedTarget<AActor>();

	// For actor-component-less generation the local execution source has no target actor.
	// The original source (e.g. the UPCGComponent on the user's actor) typically does.
	if (!HitProxyTargetActor)
	{
		if (IPCGGraphExecutionSource* OriginalSource = ExecutionSource->GetExecutionState().GetOriginalSource())
		{
			HitProxyTargetActor = OriginalSource->GetExecutionState().GetTypedTarget<AActor>();
		}
	}
#endif // WITH_EDITOR

	UFastGeoContainer* FastGeo = UFastGeoContainer::CreateTransient(World);
	if (!FastGeo)
	{
		UE_LOG(LogPCG, Error, TEXT("Failed to create a transient FastGeoContainer, geometry will not be created."));
		return true;
	}

	const FString DebugName = ExecutionSource->GetExecutionState().GetDebugName();
	TUniquePtr<FFastGeoComponentCluster> ComponentCluster = MakeUnique<FFastGeoComponentCluster>(FastGeo, *FString::Printf(TEXT("FastGeoComponentCluster_%s"), *DebugName));

	const int32 NumToCreate = FMath::Min(PrimitiveInfos.Num(), PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER);

	MeshBounds.SetNumUninitialized(NumToCreate);

	for (int32 DescIndex = 0; DescIndex < NumToCreate; ++DescIndex)
	{
		FPCGPrimitiveInfo& PrimitiveInfo = PrimitiveInfos[DescIndex];
		FPCGProceduralISMComponentDescriptor& Desc = PrimitiveInfo.Descriptor;

		TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem> SpatialHashes;
		FBox BoundsOfAllCells(EForceInit::ForceInit);

		PopulateHashes(PrimitiveInfo, SpatialHashes, BoundsOfAllCells);

		if (BoundsOfAllCells.IsValid)
		{
			Desc.WorldBounds = Desc.WorldBounds.Overlap(BoundsOfAllCells);
		}

		FFastGeoProceduralISMComponent& FastGeoComponent = static_cast<FFastGeoProceduralISMComponent&>(ComponentCluster->AddComponent(FFastGeoProceduralISMComponent::Type));
		FastGeoComponent.InitializeFromComponentDescriptor(Desc);
		FastGeoComponent.SetCustomPrimitiveData(CustomPrimitiveData.GetViewForIndex(DescIndex));
		FastGeoComponent.SetSpatialHashes(MoveTemp(SpatialHashes));
#if WITH_EDITOR
		FastGeoComponent.SetHitProxyTargetActor(HitProxyTargetActor);
#endif

		MeshBounds[DescIndex] = Desc.StaticMesh->GetBoundingBox();
	}

	ensure(ComponentCluster->HasComponents());

	FastGeo->AddComponentCluster(ComponentCluster.Get());

	// Disable the default reference collection path as it is currently too costly for runtime use. Instead manually collect references specific to the PISMC below.
	FastGeo->OnCreated(/*bCollectReferences=*/false);

	FastGeo->PrecachePSOs();

	FastGeo->Register();

	int32 ComponentIndex = 0;
	FastGeo->ForEachComponentCluster([This=this, &ComponentIndex](FFastGeoComponentCluster& InComponentCluster)
	{
		InComponentCluster.ForEachComponent([This, &ComponentIndex](FFastGeoComponent& InComponent)
		{
			check(This->PrimitiveInfos.IsValidIndex(ComponentIndex));
			const FPCGProceduralISMComponentDescriptor& Desc = This->PrimitiveInfos[ComponentIndex].Descriptor;

			// If not true, weakptr assignment below will fail.
			check(InComponent.GetOwnerComponentCluster());

			This->Components.Add(&InComponent);
			This->InstanceCounts.Add(Desc.NumInstances);

			++ComponentIndex;
		});
	});

	UPCGManagedFastGeoContainer* ManagedPrimitives = FPCGContext::NewObject_AnyThread<UPCGManagedFastGeoContainer>(InContext, Cast<UObject>(ExecutionSource));
	ManagedPrimitives->SetFastGeoContainer(FastGeo);
	ManagedPrimitives->SetObjectReferences(CollectObjectReferences());

	FPCGManagedResourceContainerHelper ContainerHelper(ExecutionSource);
	if (ensure(ContainerHelper.IsValid()))
	{
		ContainerHelper.AddManagedResource(ManagedPrimitives);
	}

	return true;
}

FBox FPCGPrimitiveFactoryFastGeoPISMC::GetMeshBounds(int32 InPrimitiveIndex) const
{
	return ensure(MeshBounds.IsValidIndex(InPrimitiveIndex)) ? MeshBounds[InPrimitiveIndex] : FBox();
}

TArray<TObjectPtr<UObject>> FPCGPrimitiveFactoryFastGeoPISMC::CollectObjectReferences()
{
	TArray<TObjectPtr<UObject>> ObjectReferences;
	ObjectReferences.Reserve(PrimitiveInfos.Num() * 4); // Heuristic

	for (const FPCGPrimitiveInfo& PrimitiveInfo : PrimitiveInfos)
	{
		const FPCGProceduralISMComponentDescriptor& Descriptor = PrimitiveInfo.Descriptor;

		ObjectReferences.Add(Descriptor.StaticMesh.Get());

		if (Descriptor.OverlayMaterial)
		{
			ObjectReferences.Add(Descriptor.OverlayMaterial);
		}

		ObjectReferences.Append(Descriptor.OverrideMaterials);
	}

	return ObjectReferences;
}
