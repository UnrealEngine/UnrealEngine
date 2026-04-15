// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionTessellateModifier.generated.h"

#define UE_API MESHPARTITIONEDITOR_API

namespace UE::MeshPartition
{

UENUM()
enum class ETessellateModifierMethod : uint8
{
	/** GLSL-style tessellation, uniformly increases resolution on all triangles within Modifier bounds */
	UniformRings UMETA(DisplayName = "Uniform Rings (GLSL-style)"),

	/** GLSL-style tessellation, resolution increases gradually towards Modifier center */
	AdaptiveRings UMETA(DisplayName = "Adaptive Rings (GLSL-style)"),

	/** Adaptive Red-Green tessellation, resolution increases gradually towards Modifier center */
	AdaptiveRegular  UMETA(DisplayName = "Adaptive Regular (Red Green)"),
};

UCLASS(MinimalAPI, meta=(BlueprintSpawnableComponent, MegaMeshClassVersion = "2"))
class UTessellateModifier : public MeshPartition::UModifierComponent
{
	GENERATED_BODY()
	
public:

	UE_API UTessellateModifier();

	// UObject
	UE_API virtual void Serialize(FArchive& Ar) override;
protected:

	// MeshPartition::UModifierComponent
	UE_API virtual TArray<FBox> ComputeBounds() const override;
	UE_API virtual TSharedPtr<const MeshPartition::IModifierBackgroundOp> CreateBackgroundOp(const MeshPartition::EBuildType InBuildType) const override;
	UE_API virtual FGuid GetCodeVersionKey() const override;
	virtual bool IsContiguous() const override { return true; }
	UE_API virtual void DrawVisualization(const FSceneView* View, FPrimitiveDrawInterface* PDI) const override;
	UE_API virtual void GatherDependencies(MeshPartition::IDependencyInterface& Dependencies) const override;

	UE_API FBox ComputeLocalBounds() const;

	/** Region affected by the tessellation */
	UPROPERTY(EditAnywhere, Category = Tessellation)
	FVector3d Extents = FVector3d(1000, 1000, 1000);

	/** Type of tessellation to perform */
	UPROPERTY(EditAnywhere, Category = Tessellation)
	MeshPartition::ETessellateModifierMethod TessellationMethod = MeshPartition::ETessellateModifierMethod::AdaptiveRegular;

	/** If true, the Level value is ignored and the target edge length is used to compute refinement level for each triangle */
	UPROPERTY(EditAnywhere, Category = Resolution)
	bool bUseTargetEdgeLength = false;

	/** Fixed number of tessellation passes to perform */
	UPROPERTY(EditAnywhere, Category = Resolution, meta = (EditCondition = "!bUseTargetEdgeLength", UIMin = 0, UIMax = 10, ClampMin = 0))
	int32 Level = 1;

	/** Perform a number of tessellation passes needed to hit the target edge length */
	UPROPERTY(EditAnywhere, Category = Resolution, meta = (EditCondition = "bUseTargetEdgeLength", UIMin = 1.0, UIMax = 10000.0, ClampMin = 0.01, ClampMax = 1000000.0))
	float TargetEdgeLength = 100.0;

	/** When using the target edge length, limit the tessellation level per triangle to this value to avoid excessive computation */
	UPROPERTY(EditAnywhere, Category = Resolution, meta = (EditCondition = "bUseTargetEdgeLength", UIMin = 0, UIMax = 10, ClampMin = 0))
	int32 MaxLevel = 4;

	/** Whether to visualize the modifier bounds */
	UPROPERTY(EditAnywhere, Category = Tessellation)
	bool bDrawLocalBounds = true;

};
} // namespace UE::MeshPartition

#undef UE_API
