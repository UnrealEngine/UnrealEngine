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

USTRUCT()
struct FMeshPartitionTransformerSimplificationSettings
{
	GENERATED_BODY()

	/**
	 * If positive, acceptable geometric deviation from the input surface, otherwise unused.
	 * Will not decimate further than specified MinTrianglesFraction, and will always decimate
	 * at least to MaxTrianglesFraction (regardless of error tolerance). This is the recommended
	 * way of controlling detail.
	 */
	UPROPERTY(EditAnywhere, Category = "Simplification")
	float ErrorTolerance = 0.f;
	
	/**
	 * If positive, maximum edge length to simplify up to. This is less useful, since it is not
	 * aware of actual geometric error.
	 */
	UPROPERTY(EditAnywhere, Category = "Simplification")
	float EdgeLength = 0.f;

	/**
	 * Keep at least this fraction of the input triangles. Only applies when using error tolerance criterion.
	 */
	UPROPERTY(EditAnywhere, Category = "Simplification", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", EditCondition = "ErrorTolerance > 0"))
	float MinTrianglesFraction = 0.1f;

	/**
	 * Maximum fraction of triangles to retain. The simplifier will always decimate at least to this
	 * fraction of the input, even if the error tolerance would otherwise prevent further collapses.
	 * Below this threshold, simplification continues only while collapses stay within the error tolerance.
	 * Only applies when using error tolerance criterion. Default 1 = no maximum (error tolerance alone governs).
	 */
	UPROPERTY(EditAnywhere, Category = "Simplification", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", EditCondition = "ErrorTolerance > 0"))
	float MaxTrianglesFraction = 1.0f;

	/**
	 * Scaling term to re-balance the geometric and attribute layer influence of the simplifier. 
	 * This value should reflect the relative scale of feature size of terrain vs standard assets.
	 * Increasing this value boosts the preservation of attributes (normals, tangents, UVs), but
	 * increasing it excessively will degrade geometric fidelity.
	 */
	UPROPERTY(EditAnywhere, Category = "Simplification")
	float ScaleCorrection = 100.0f;

	/**
	 * Regularization weight that can help to produce higher intrinsic quality in flat areas. 
	 */
	UPROPERTY(EditAnywhere, Category = "Simplification")
	float MeshRegularization = 0.0005f;

};

USTRUCT()
struct FLODSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "LOD")
	bool bReduceMesh = false;

	UPROPERTY(EditAnywhere, Category = "LOD", meta = (EditCondition = "bReduceMesh"))
	FMeshPartitionTransformerSimplificationSettings SimplifierSettings;
};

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
