// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryISKMC.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGManagedResource.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Helpers/PCGActorHelpers.h"

bool FPCGPrimitiveFactoryISKMC::Create(FPCGContext* InContext, AActor* InTargetActor, const FPCGSoftSkinnedMeshComponentDescriptor& InDesc, uint64 InSettingsUID, const FPCGCrc& InSettingsCrc)
{
	UPCGComponent* SourceComponent = Cast<UPCGComponent>(InContext->ExecutionSource.Get());
	check(SourceComponent);

	FPCGSkinnedMeshComponentBuilderParams Params;
	Params.Descriptor = InDesc;
	Params.NumCustomDataFloats = 0; // This is the num custom floats allocated in CPU memory.

	// If the root actor we're binding to is movable, then the component should be movable by default
	if (USceneComponent* SceneComponent = InTargetActor->GetRootComponent())
	{
		Params.Descriptor.Mobility = SceneComponent->Mobility;
	}

	ensure(InSettingsCrc.IsValid());
	Params.SettingsCrc = InSettingsCrc;

	// TODO - not sure this is a good managed resource object to use, could make procedural variant?
	UPCGManagedISKMComponent* ManagedComponent = UPCGActorHelpers::GetOrCreateManagedABMC(InTargetActor, SourceComponent, Params, InContext);

	if (ManagedComponent)
	{
		Component = ManagedComponent->GetComponent();
		NumInstances = InDesc.NumInstancesGPUOnly;

		ManagedComponent->SetCrc(InContext->DependenciesCrc);
	}

	return ManagedComponent != nullptr;
}
