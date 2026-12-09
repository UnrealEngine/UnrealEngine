// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryComponentBase.h"

#include "PCGContext.h"
#include "PCGGraphExecutionStateInterface.h"
#include "PCGManagedResourceContainer.h"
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

bool FPCGPrimitiveFactoryComponentBase::WritePrimitiveInfo(int32 InPrimitiveIndex, TFunctionRef<void(const FPrimitiveSceneInfoData&)> InWrite) const
{
	if (ensure(Components.IsValidIndex(InPrimitiveIndex)) && Components[InPrimitiveIndex].IsValid())
	{
		// The component's render state only changes on the game thread, so the entity stays through the write.
		const FPrimitiveSceneInfoData& PrimitiveInfo = Components[InPrimitiveIndex]->GetSceneData();
		if (PrimitiveInfo.GetStateStreamHandle().IsHandleValid())
		{
			InWrite(PrimitiveInfo);
			return true;
		}
	}
	return false;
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
	IPCGGraphExecutionSource* ExecutionSource = InContext->ExecutionSource.Get();
	if (!ExecutionSource)
	{
		return true;
	}

	if (!FPCGManagedResourceConstContainerHelper(ExecutionSource).IsValid())
	{
		UE_LOGF(LogPCG, Error, "Component primitive factories require an execution source that owns managed resources.");
		return true;
	}

	if (!TargetActor)
	{
		UE_LOGF(LogPCG, Error, "Component primitive factories require a target actor to attach their components to.");
		return true;
	}

	const int32 NumToCreate = FMath::Min(PrimitiveInfos.Num(), PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER);

	while (NumPrimitivesProcessed < NumToCreate)
	{
		FPCGPrimitiveSpawnInfo& PrimitiveInfo = PrimitiveInfos[NumPrimitivesProcessed];

		TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem> Hashes;
		PopulateHashesAndTightenBounds(PrimitiveInfo, ExecutionSource->GetExecutionState().GetBounds(), Hashes);

		FBox BoundingBox(ForceInit);
		if (UPrimitiveComponent* Component = CreateComponent(ExecutionSource, PrimitiveInfo, MoveTemp(Hashes), BoundingBox))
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
