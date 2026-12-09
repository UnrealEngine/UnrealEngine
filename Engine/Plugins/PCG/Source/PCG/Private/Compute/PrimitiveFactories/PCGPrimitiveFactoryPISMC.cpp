// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryPISMC.h"

#include "Components/PCGProceduralISMComponent.h"
#include "Components/PCGProceduralISMComponentDescriptor.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"

#include "InstanceDataSceneProxy.h"

UPrimitiveComponent* FPCGPrimitiveFactoryPISMC::CreateComponent(IPCGGraphExecutionSource* InExecutionSource, FPCGPrimitiveSpawnInfo& InOutPrimitiveInfo, TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem>&& InSpatialHashes, FBox& OutMeshBounds)
{
	const FPCGStaticMeshDescriptorWrapper* Wrapper = InOutPrimitiveInfo.DescriptorWrapper.GetPtr<FPCGStaticMeshDescriptorWrapper>();
	if (!ensure(Wrapper))
	{
		return nullptr;
	}

	FPCGProceduralISMComponentDescriptor Desc;
	Desc = Wrapper->Descriptor;
	Desc.NumInstances = InOutPrimitiveInfo.NumInstances;
	Desc.NumCustomFloats = InOutPrimitiveInfo.NumCustomFloats;
	Desc.WorldBounds = InOutPrimitiveInfo.WorldBounds;
	OutMeshBounds = Wrapper->GetMeshBounds();

	FPCGProceduralISMCBuilderParameters Params =
	{
		.Descriptor = MoveTemp(Desc),
		.CustomPrimitiveData = InOutPrimitiveInfo.CustomPrimitiveDataIndex >= 0 ? CustomPrimitiveData.GetViewForIndex(InOutPrimitiveInfo.CustomPrimitiveDataIndex) : TConstArrayView<float>(),
		.bAllowDescriptorChanges = false,
	};

	UPCGManagedProceduralISMComponent* ManagedComponent = PCGManagedProceduralISMComponent::GetOrCreateManagedProceduralISMC(TargetActor, InExecutionSource, /*InSettingsUID=*/0, MoveTemp(Params));
	if (ManagedComponent)
	{
		UPCGProceduralISMComponent* PISMC = ManagedComponent->GetComponent();
		PISMC->SetSpatialHashes(MoveTemp(InSpatialHashes));
		return PISMC;
	}

	return nullptr;
}
