// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Engine/StaticMesh.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionMeshSkirt.h"
#include "MeshPartitionTransformer.h"
#include "Engine/CollisionProfile.h"

#include "MeshPartitionStaticMeshTransformer.generated.h"

#define UE_API MESHPARTITIONEDITOR_API

class UStaticMesh;

namespace UE::MeshPartition
{

/**
 * Mesh Partition Transformer producing and attaching a static mesh component for each transformer unit present in the execution context.
 */
USTRUCT(MinimalAPI)
struct FStaticMeshTransformer : public MeshPartition::FTransformer
{
	GENERATED_BODY()

public:
	UE_API virtual bool Execute(MeshPartition::FTransformerContext& InTransformerContext) const override;

	UE_API virtual void GatherDependencies(MeshPartition::IDependencyInterface& InDependencies) const override;

private:
	TArray<UStaticMesh*> CreateStaticMeshes(MeshPartition::FTransformerContext& InTransformerContext) const;

	void BuildStaticMesh(MeshPartition::FTransformerContext& InTransformerContext, UE::Tasks::TTask<TArray<UStaticMesh*>>& InCreateStaticMeshesTask, const int32 InTransformerUnitIndex) const;

	void FinalizeStaticMeshes(MeshPartition::FTransformerContext& InTransformerContext, UE::Tasks::TTask<TArray<UStaticMesh*>>& InCreateStaticMeshesTask) const;

private:
	UPROPERTY(EditAnywhere, Category = "Collision")
	FCollisionProfileName CollisionProfile = UCollisionProfile::NoCollision_ProfileName;

	UPROPERTY(EditAnywhere, Category = "Static Mesh")
	TArray<MeshPartition::FLODSettings> LODs;

	UPROPERTY(EditAnywhere, Category = "Static Mesh")
	EStaticMeshLODStreaming LODStreaming = EStaticMeshLODStreaming::Default;

	UPROPERTY(EditAnywhere, Category = "Static Mesh")
	FPerPlatformInt NumStreamedLODs;

	UPROPERTY(EditAnywhere, Category = "Static Mesh")
	bool bCanEverAffectNavigation = false;

	UPROPERTY(EditAnywhere, Category = "Static Mesh|Skirt")
	bool bApplyMeshSkirt = false;

	UPROPERTY(EditAnywhere, Category = "Static Mesh|Skirt", meta = (EditCondition = "bApplyMeshSkirt"))
	FMeshSkirtSettings MeshSkirtSettings;

	UPROPERTY(EditAnywhere, Category = "Nanite")
	bool bUseNanite = true;

	UPROPERTY(EditAnywhere, Category = "Nanite", meta = (EditCondition = "bUseNanite", DisplayName = "Generate Fallback Mesh"))
	ENaniteGenerateFallback NaniteFallbackMode = ENaniteGenerateFallback::Enabled;

	UPROPERTY(EditAnywhere, Category = "Nanite", meta = (EditCondition = "bUseNanite"))
	ENaniteFallbackTarget NaniteFallbackTarget = ENaniteFallbackTarget::PercentTriangles;

	UPROPERTY(EditAnywhere, Category = "Nanite", meta = (EditCondition = "bUseNanite && NaniteFallbackTarget == ENaniteFallbackTarget::PercentTriangles", ClampMin = "0.0", ClampMax = "1.0"))
	float NaniteFallbackPercentTriangles = 0.2f;

	UPROPERTY(EditAnywhere, Category = "Nanite", meta = (EditCondition = "bUseNanite && NaniteFallbackTarget == ENaniteFallbackTarget::RelativeError", ClampMin = "0.0"))
	float NaniteFallbackRelativeError = 1.0f;
};

} // namespace UE::MeshPartition

#undef UE_API
