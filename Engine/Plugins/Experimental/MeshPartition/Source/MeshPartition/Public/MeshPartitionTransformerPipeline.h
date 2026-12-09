// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "Engine/DataAsset.h"
#include "StructUtils/InstancedStruct.h"
#include "MeshPartitionTransformer.h"

#include "MeshPartitionTransformerPipeline.generated.h"

#define UE_API MESHPARTITION_API

namespace UE::MeshPartition
{

struct IDependencyInterface;

/**
 * Asset describing a transformer pipeline. Can be used in mesh partition definition variants.
 */
UCLASS(MinimalAPI)
class UTransformerPipeline : public UDataAsset
{
	GENERATED_BODY()

public:
	const TArray<TInstancedStruct<MeshPartition::FTransformer>>& GetTransformers() const { return Transformers;	}

#if WITH_EDITOR
	void SetTransformers(TArray<TInstancedStruct<MeshPartition::FTransformer>> InTransformers) { Transformers = MoveTemp(InTransformers); }
#endif // WITH_EDITOR

#if WITH_EDITOR
	UE_API void GatherDependencies(MeshPartition::IDependencyInterface& InDependencies) const;
#endif // WITH_EDITOR

private:
	UPROPERTY(EditAnywhere, Category = "Pipeline", Meta = (ExcludeBaseStruct))
	TArray<TInstancedStruct<MeshPartition::FTransformer>> Transformers;
};

} // namespace UE::MeshPartition

#undef UE_API
