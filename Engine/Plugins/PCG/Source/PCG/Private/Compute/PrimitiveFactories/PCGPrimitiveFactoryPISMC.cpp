// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryPISMC.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "Components/PCGProceduralISMComponent.h"

bool FPCGPrimitiveFactoryPISMC::Create(FPCGContext* InContext, AActor* InTargetActor, const FPCGProceduralISMComponentDescriptor& InDesc, uint64 InSettingsUID)
{
	UPCGComponent* SourceComponent = Cast<UPCGComponent>(InContext->ExecutionSource.Get());
	check(SourceComponent);

	FPCGProceduralISMCBuilderParameters Params;
	Params.Descriptor = InDesc;
	Params.bAllowDescriptorChanges = false;

	UPCGManagedProceduralISMComponent* ManagedComponent = PCGManagedProceduralISMComponent::GetOrCreateManagedProceduralISMC(InTargetActor, SourceComponent, InSettingsUID, Params);

	if (ManagedComponent)
	{
		Component = ManagedComponent->GetComponent();
		NumInstances = InDesc.NumInstances;

		ManagedComponent->SetCrc(InContext->DependenciesCrc);
	}

	return ManagedComponent != nullptr;
}
