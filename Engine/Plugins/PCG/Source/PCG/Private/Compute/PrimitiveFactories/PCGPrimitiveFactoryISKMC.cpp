// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryISKMC.h"

#include "Components/PCGProceduralISKMComponent.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGSkinnedMeshDescriptor.h"

#include "InstanceDataSceneProxy.h"

UPrimitiveComponent* FPCGPrimitiveFactoryISKMC::CreateComponent(IPCGGraphExecutionSource* InExecutionSource, FPCGPrimitiveSpawnInfo& InOutPrimitiveInfo, TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem>&& InSpatialHashes, FBox& OutMeshBounds)
{
	const FPCGSkinnedMeshDescriptorWrapper* Wrapper = InOutPrimitiveInfo.DescriptorWrapper.GetPtr<FPCGSkinnedMeshDescriptorWrapper>();
	if (!ensure(Wrapper))
	{
		return nullptr;
	}

	FPCGSoftSkinnedMeshComponentDescriptor Desc = Wrapper->Descriptor;
	Desc.bIsInstanceDataGPUOnly = true;
	Desc.NumInstancesGPUOnly = InOutPrimitiveInfo.NumInstances;
	Desc.NumCustomDataFloatsGPUOnly = InOutPrimitiveInfo.NumCustomFloats;
	Desc.PrimitiveBoundsOverride = InOutPrimitiveInfo.WorldBounds;

	// Not supported without CPU instance data.
	Desc.bAffectDynamicIndirectLighting = false;
	Desc.bAffectDistanceFieldLighting = false;

	OutMeshBounds = Wrapper->GetMeshBounds();

	FPCGProceduralISKMCBuilderParameters Params =
	{
		.Descriptor = MoveTemp(Desc),
		.CustomPrimitiveData = InOutPrimitiveInfo.CustomPrimitiveDataIndex >= 0 ? CustomPrimitiveData.GetViewForIndex(InOutPrimitiveInfo.CustomPrimitiveDataIndex) : TConstArrayView<float>(),
	};

	UPCGManagedProceduralISKMComponent* ManagedComponent = PCGManagedProceduralISKMComponent::GetOrCreateManagedProceduralISKMC(TargetActor, InExecutionSource, /*InSettingsUID=*/0, MoveTemp(Params));
	if (ManagedComponent)
	{
		UPCGProceduralISKMComponent* ISKMC = ManagedComponent->GetComponent();
		ISKMC->SetSpatialHashes(MoveTemp(InSpatialHashes));
		return ISKMC;
	}

	return nullptr;
}
