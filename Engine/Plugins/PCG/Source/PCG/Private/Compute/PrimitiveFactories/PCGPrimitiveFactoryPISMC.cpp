// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryPISMC.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGModule.h"
#include "Components/PCGProceduralISMComponent.h"
#include "Compute/PCGComputeCommon.h"

#include "PrimitiveSceneInfo.h"
#include "Engine/StaticMesh.h"
#include "Components/PrimitiveComponent.h"

FPrimitiveSceneProxy* FPCGPrimitiveFactoryPISMC::GetSceneProxy(int32 InPrimitiveIndex) const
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

int32 FPCGPrimitiveFactoryPISMC::GetNumInstances(int32 InPrimitiveIndex) const
{
	return NumInstances.IsValidIndex(InPrimitiveIndex) ? NumInstances[InPrimitiveIndex] : -1;
}

bool FPCGPrimitiveFactoryPISMC::IsRenderStateCreated() const
{
	for (int32 Index = 0; Index < GetNumPrimitives(); ++Index)
	{
		FPrimitiveSceneProxy* SceneProxy = GetSceneProxy(Index);
		if (!SceneProxy || !SceneProxy->GetPrimitiveSceneInfo() || SceneProxy->GetPrimitiveSceneInfo()->GetInstanceSceneDataOffset() == -1)
		{
			return false;
		}
	}

	return true;
}

void FPCGPrimitiveFactoryPISMC::Initialize(FParameters&& InParameters)
{
	Descriptors = MoveTemp(InParameters.Descriptors);
	CustomPrimitiveData = MoveTemp(InParameters.CustomPrimitiveData);
	TargetActor = InParameters.TargetActor;
}

bool FPCGPrimitiveFactoryPISMC::Create(FPCGContext* InContext)
{
	UPCGComponent* SourceComponent = Cast<UPCGComponent>(InContext->ExecutionSource.Get());
	if (!SourceComponent)
	{
		if (InContext->ExecutionSource.IsValid())
		{
			UE_LOG(LogPCG, Error, TEXT("FPCGPrimitiveFactoryPISMC: This primitive factory currently requires a PCG component execution source."));
		}

		return true;
	}

	const int32 NumToCreate = FMath::Min(Descriptors.Num(), PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER);

	while (NumPrimitivesProcessed < NumToCreate)
	{
		FPCGProceduralISMComponentDescriptor& Desc = Descriptors[NumPrimitivesProcessed];

		const int32 PrimNumInstances = Desc.NumInstances;
		FBox BoundingBox = Desc.StaticMesh.IsValid() ? Desc.StaticMesh->GetBoundingBox() : FBox{};

		FPCGProceduralISMCBuilderParameters Params =
		{
			.Descriptor = MoveTemp(Desc),
			.CustomPrimitiveData = CustomPrimitiveData.GetViewForIndex(NumPrimitivesProcessed),
			.bAllowDescriptorChanges = false,
		};
		
		UPCGManagedProceduralISMComponent* ManagedComponent = PCGManagedProceduralISMComponent::GetOrCreateManagedProceduralISMC(TargetActor, SourceComponent, /*InSettingsUID=*/0, MoveTemp(Params));

		if (ManagedComponent)
		{
			Components.Add(ManagedComponent->GetComponent());
			NumInstances.Add(PrimNumInstances);
			MeshBounds.Add(MoveTemp(BoundingBox));
		}

		++NumPrimitivesProcessed;

		if (NumPrimitivesProcessed < NumToCreate && InContext->AsyncState.ShouldStop())
		{
			return false;
		}
	}

	return NumPrimitivesProcessed == NumToCreate;
}

FBox FPCGPrimitiveFactoryPISMC::GetMeshBounds(int32 InPrimitiveIndex) const
{
	return ensure(MeshBounds.IsValidIndex(InPrimitiveIndex)) ? MeshBounds[InPrimitiveIndex] : FBox();
}
