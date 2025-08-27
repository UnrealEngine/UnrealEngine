// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryISKMC.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGManagedResource.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Helpers/PCGActorHelpers.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/SkinnedAsset.h"

FPrimitiveSceneProxy* FPCGPrimitiveFactoryISKMC::GetSceneProxy(int32 InPrimitiveIndex) const
{
	if (ensure(Components.IsValidIndex(InPrimitiveIndex)))
	{
		return Components[InPrimitiveIndex].IsValid() ? Components[InPrimitiveIndex]->GetSceneProxy() : nullptr;
	}
	else
	{
		return nullptr;
	}
}

int32 FPCGPrimitiveFactoryISKMC::GetNumInstances(int32 InPrimitiveIndex) const
{
	return NumInstances.IsValidIndex(InPrimitiveIndex) ? NumInstances[InPrimitiveIndex] : -1;
}

bool FPCGPrimitiveFactoryISKMC::IsRenderStateCreated() const
{
	for (const TWeakObjectPtr<UPrimitiveComponent>& Component : Components)
	{
		if (Component.IsValid() && !Component->GetSceneProxy())
		{
			return false;
		}
	}

	return true;
}

void FPCGPrimitiveFactoryISKMC::Initialize(FParameters&& InParameters)
{
	Descriptors = InParameters.Descriptors;
	TargetActor = InParameters.TargetActor;
}

bool FPCGPrimitiveFactoryISKMC::Create(FPCGContext* InContext)
{
	UPCGComponent* SourceComponent = Cast<UPCGComponent>(InContext->ExecutionSource.Get());
	check(SourceComponent);

	FPCGSkinnedMeshComponentBuilderParams Params;
	Params.NumCustomDataFloats = 0; // This is the num custom floats allocated in CPU memory.

	// If the root actor we're binding to is movable, then the component should be movable by default
	if (USceneComponent* SceneComponent = TargetActor->GetRootComponent())
	{
		Params.Descriptor.Mobility = SceneComponent->Mobility;
	}

	bool bAnyCreated = false;

	while (NumPrimitivesProcessed < Descriptors.Num())
	{
		const FPCGSoftSkinnedMeshComponentDescriptor& Desc = Descriptors[NumPrimitivesProcessed];

		Params.Descriptor = Desc;

		// TODO - not sure this is a good managed resource object to use, could make procedural variant?
		UPCGManagedISKMComponent* ManagedComponent = UPCGActorHelpers::GetOrCreateManagedABMC(TargetActor, SourceComponent, Params, InContext);

		if (ManagedComponent)
		{
			Components.Add(ManagedComponent->GetComponent());
			NumInstances.Add(Desc.NumInstancesGPUOnly);
			MeshBounds.Add(Desc.SkinnedAsset->GetBounds().GetBox());
		}

		++NumPrimitivesProcessed;

		if (NumPrimitivesProcessed < Descriptors.Num() && InContext->AsyncState.ShouldStop())
		{
			return false;
		}
	}

	return NumPrimitivesProcessed == Descriptors.Num();
}

FBox FPCGPrimitiveFactoryISKMC::GetMeshBounds(int32 InPrimitiveIndex) const
{
	return ensure(MeshBounds.IsValidIndex(InPrimitiveIndex)) ? MeshBounds[InPrimitiveIndex] : FBox();
}
