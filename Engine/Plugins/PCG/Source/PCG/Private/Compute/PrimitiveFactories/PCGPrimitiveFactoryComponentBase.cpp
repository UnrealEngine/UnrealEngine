// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryComponentBase.h"

#include "PCGComponent.h"
#include "PCGComponentExecutionState.h"
#include "PCGContext.h"
#include "PCGModule.h"
#include "Compute/PCGComputeCommon.h"

#include "Components/PrimitiveComponent.h"
#include "Math/UnrealMathUtility.h"

FPrimitiveSceneProxy* FPCGPrimitiveFactoryComponentBase::GetSceneProxy(int32 InPrimitiveIndex) const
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

int32 FPCGPrimitiveFactoryComponentBase::GetNumInstances(int32 InPrimitiveIndex, int32 InCellID) const
{
	if (ensure(PrimitiveInfos.IsValidIndex(InPrimitiveIndex)))
	{
		for (const FPCGInstanceRange& InstanceRange : PrimitiveInfos[InPrimitiveIndex].InstanceRanges)
		{
			if (InstanceRange.GetCellID() == InCellID)
			{
				return InstanceRange.GetNumInstances();
			}
		}
	}

	return 0;
}

int32 FPCGPrimitiveFactoryComponentBase::GetNumInstancesTotal(int32 InPrimitiveIndex) const
{
	int32 NumInstances = 0;

	if (ensure(PrimitiveInfos.IsValidIndex(InPrimitiveIndex)))
	{
		for (const FPCGInstanceRange& InstanceRange : PrimitiveInfos[InPrimitiveIndex].InstanceRanges)
		{
			NumInstances += InstanceRange.GetNumInstances();
		}
	}

	return NumInstances;
}

bool FPCGPrimitiveFactoryComponentBase::IsRenderStateCreated() const
{
	for (int32 Index = 0; Index < GetNumPrimitives(); ++Index)
	{
		if (!GetSceneProxy(Index))
		{
			return false;
		}
	}

	return true;
}

bool FPCGPrimitiveFactoryComponentBase::IsAnyRenderStateDirty() const
{
	for (const TWeakObjectPtr<UPrimitiveComponent>& WeakComp : Components)
	{
		const UPrimitiveComponent* Comp = WeakComp.Get();
		if (Comp && Comp->IsRenderStateDirty())
		{
			return true;
		}
	}

	return false;
}

void FPCGPrimitiveFactoryComponentBase::Initialize(FParameters&& InParameters)
{
	PrimitiveInfos = MoveTemp(InParameters.PrimitiveSpawnInfos);
	CustomPrimitiveData = MoveTemp(InParameters.CustomPrimitiveData);
	TargetActor = InParameters.TargetActor;
}

bool FPCGPrimitiveFactoryComponentBase::Create(FPCGContext* InContext)
{
	UPCGComponent* SourceComponent = Cast<UPCGComponent>(InContext->ExecutionSource.Get());
	if (!SourceComponent)
	{
		if (InContext->ExecutionSource.IsValid())
		{
			UE_LOGF(LogPCG, Error, "Component primitive factories currently require a PCG component execution source.");
		}

		return true;
	}

	const int32 NumToCreate = FMath::Min(PrimitiveInfos.Num(), PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER);

	while (NumPrimitivesProcessed < NumToCreate)
	{
		FPCGPrimitiveSpawnInfo& PrimitiveInfo = PrimitiveInfos[NumPrimitivesProcessed];

		TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem> Hashes;
		PopulateHashesAndTightenBounds(PrimitiveInfo, SourceComponent->GetExecutionState().GetBounds(), Hashes);

		FBox BoundingBox(ForceInit);
		if (UPrimitiveComponent* Component = CreateComponent(SourceComponent, PrimitiveInfo, MoveTemp(Hashes), BoundingBox))
		{
			Components.Add(Component);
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

FBox FPCGPrimitiveFactoryComponentBase::GetMeshBounds(int32 InPrimitiveIndex) const
{
	return ensure(MeshBounds.IsValidIndex(InPrimitiveIndex)) ? MeshBounds[InPrimitiveIndex] : FBox();
}
