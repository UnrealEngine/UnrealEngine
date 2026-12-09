// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryFastGeoPISMC.h"

#include "Components/PCGManagedFastGeoContainer.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGModule.h"

#include "FastGeoStreamingModule.h"
#include "InstanceDataSceneProxy.h"
#include "Components/PCGProceduralISMComponentDescriptor.h"
#include "Compute/PCGComputeCommon.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "Engine/World.h"

bool FPCGPrimitiveFactoryFastGeoPISMC::IsRenderStateCreated() const
{
	if (Components.IsEmpty())
	{
		return true;
	}

	// Registration is driven by the subsystem; wait for the OnRegistered callback.
	if (!*bFastGeoRegistered)
	{
		return false;
	}

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < GetNumPrimitives(); ++PrimitiveIndex)
	{
		if (!GetSceneProxy(PrimitiveIndex))
		{
			return false;
		}
	}

	return true;
}

bool FPCGPrimitiveFactoryFastGeoPISMC::IsAnyRenderStateDirty() const
{
	if (!*bFastGeoRegistered)
	{
		return false;
	}

	for (const FWeakFastGeoComponent& WeakComp : Components)
	{
		if (FFastGeoPrimitiveComponent* Comp = static_cast<FFastGeoPrimitiveComponent*>(WeakComp.Get()))
		{
			if (Comp->IsRenderStateDirty())
			{
				return true;
			}
		}
	}

	return false;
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

bool FPCGPrimitiveFactoryFastGeoPISMC::WritePrimitiveInfo(int32 InPrimitiveIndex, TFunctionRef<void(const FPrimitiveSceneInfoData&)> InWrite) const
{
	if (ensure(Components.IsValidIndex(InPrimitiveIndex)) && Components[InPrimitiveIndex].Get())
	{
		// An async render state job may be adding or removing the primitive: the component runs the write under its lock.
		return static_cast<FFastGeoPrimitiveComponent*>(Components[InPrimitiveIndex].Get())->WritePrimitiveInfo(InWrite);
	}
	return false;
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
	PrimitiveInfos = MoveTemp(InParameters.PrimitiveSpawnInfos);
	CustomPrimitiveData = MoveTemp(InParameters.CustomPrimitiveData);
}

bool FPCGPrimitiveFactoryFastGeoPISMC::Create(FPCGContext* InContext)
{
	IPCGGraphExecutionSource* ExecutionSource = InContext->ExecutionSource.Get();
	if (!ExecutionSource)
	{
		return true;
	}

	UWorld* World = ExecutionSource->GetExecutionState().GetWorld();

	AActor* HitProxyTargetActor = nullptr;
#if WITH_EDITOR
	HitProxyTargetActor = ExecutionSource->GetExecutionState().GetTypedTarget<AActor>();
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

	const FString DebugName = ExecutionSource->GetExecutionState().GetDebugName();
	const int32 NumToCreate = FMath::Min(PrimitiveInfos.Num(), PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER);
	const FBox ExecutionBounds = ExecutionSource->GetExecutionState().GetBounds();

	MeshBounds.SetNumUninitialized(NumToCreate);
	TArray<TObjectPtr<UObject>> ObjectReferences;
	ObjectReferences.Reserve(NumToCreate * 4); // Heuristic

	FFastGeoCreateRuntimeResult Result = UFastGeoContainer::CreateRuntime(World, *FString::Printf(TEXT("PCG_%s"), *DebugName), [this, NumToCreate, HitProxyTargetActor, &ExecutionBounds, &ObjectReferences](FFastGeoComponentCluster& InCluster)
	{
		for (int32 DescIndex = 0; DescIndex < NumToCreate; ++DescIndex)
		{
			FPCGPrimitiveSpawnInfo& PrimitiveInfo = PrimitiveInfos[DescIndex];

			TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem> SpatialHashes;

			PopulateHashesAndTightenBounds(PrimitiveInfo, ExecutionBounds, SpatialHashes);

			const FPCGStaticMeshDescriptorWrapper& Wrapper = PrimitiveInfo.DescriptorWrapper.Get<FPCGStaticMeshDescriptorWrapper>();
			FPCGProceduralISMComponentDescriptor Desc;
			Desc = Wrapper.Descriptor;
			Desc.NumInstances = PrimitiveInfo.NumInstances;
			Desc.NumCustomFloats = PrimitiveInfo.NumCustomFloats;
			Desc.WorldBounds = PrimitiveInfo.WorldBounds;

			FFastGeoProceduralISMComponent& FastGeoComponent = static_cast<FFastGeoProceduralISMComponent&>(InCluster.AddComponent(FFastGeoProceduralISMComponent::Type));
			FastGeoComponent.InitializeFromComponentDescriptor(Desc);
			FastGeoComponent.SetCustomPrimitiveData(PrimitiveInfo.CustomPrimitiveDataIndex >= 0 ? CustomPrimitiveData.GetViewForIndex(PrimitiveInfo.CustomPrimitiveDataIndex) : TConstArrayView<float>());
			FastGeoComponent.SetSpatialHashes(MoveTemp(SpatialHashes));
#if WITH_EDITOR
			FastGeoComponent.SetHitProxyTargetActor(HitProxyTargetActor);
#endif
			MeshBounds[DescIndex] = Desc.StaticMesh->GetBoundingBox();

			ObjectReferences.Add(Desc.StaticMesh.Get());
			if (Desc.OverlayMaterial)
			{
				ObjectReferences.Add(Desc.OverlayMaterial);
			}
			ObjectReferences.Append(Desc.OverrideMaterials);
		}

		ensure(InCluster.HasComponents());
	}, /*bCollectReferences=*/false); // Disable the default reference collection path as it is currently too costly for runtime use. Instead manually collect references specific to the PISMC in the initialization callback.

	if (!Result.Container)
	{
		UE_LOGF(LogPCG, Error, "Failed to create a runtime FastGeoContainer, geometry will not be created.");
		return true;
	}

	*bFastGeoRegistered = Result.Container->IsFullyRegistered();
	if (!*bFastGeoRegistered)
	{
		Result.Container->GetOnRegistered().AddLambda([Flag = bFastGeoRegistered]() { *Flag = true; });
	}

	for (int32 Index = 0; Index < Result.Components.Num(); ++Index)
	{
		check(PrimitiveInfos.IsValidIndex(Index));
		Components.Add(Result.Components[Index]);
		InstanceCounts.Add(PrimitiveInfos[Index].NumInstances);
	}

	UPCGManagedFastGeoContainer* ManagedPrimitives = FPCGContext::NewObject_AnyThread<UPCGManagedFastGeoContainer>(InContext, Cast<UObject>(ExecutionSource));
	ManagedPrimitives->SetFastGeoContainer(Result.Container);
	ManagedPrimitives->SetObjectReferences(MoveTemp(ObjectReferences));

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

