// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WorldPartition/HLOD/HLODModifier.h"
#include "HLODModifierMeshDestruction.generated.h"

#define UE_API WORLDPARTITIONHLODUTILITIES_API


class FDestructionMeshMergeExtension;


UCLASS(MinimalAPI)
class UWorldPartitionHLODModifierMeshDestruction : public UWorldPartitionHLODModifier
{
	GENERATED_UCLASS_BODY()

	UE_API virtual bool CanModifyHLOD(TSubclassOf<UHLODBuilder> InHLODBuilderClass) const;
	UE_API virtual void BeginHLODBuild(const FHLODBuildContext& InHLODBuildContext);
	UE_API virtual void EndHLODBuild(TArray<UActorComponent*>&InOutComponents);

private:
	FDestructionMeshMergeExtension* DestructionMeshMergeExtension;
};

#undef UE_API
