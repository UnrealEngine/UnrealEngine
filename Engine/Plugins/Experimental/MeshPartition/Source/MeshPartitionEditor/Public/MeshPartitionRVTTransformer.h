// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "MeshPartitionTransformer.h"

#include "MeshPartitionRVTTransformer.generated.h"

#define UE_API MESHPARTITIONEDITOR_API

class URuntimeVirtualTexture;

namespace UE::MeshPartition
{

/**
 * Mesh Partition Transformer binding the provided RVT to the sections present in the context.
 * Will only apply the transformation once per section.
 */
USTRUCT(MinimalAPI)
struct FRVTTransformer : public MeshPartition::FTransformer
{
	GENERATED_BODY()

public:
	UE_API virtual bool Prepare(TNotNull<AActor*> InSection) const override;

	UE_API virtual UE::Tasks::FTask Launch(MeshPartition::FTransformerContext& InTransformerContext) const override;

	UE_API virtual void GatherDependencies(MeshPartition::IDependencyInterface& InDependencies) const override;

private:
	void SetRuntimeVirtualTextures(const MeshPartition::FTransformerContext& InTransformerContext) const;

protected:
	UPROPERTY(EditAnywhere, Category = "Material|RVT")
	TArray<TObjectPtr<URuntimeVirtualTexture>> RuntimeVirtualTextures;
};

} // namespace UE::MeshPartition

#undef UE_API
