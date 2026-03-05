// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshPartitionChannel.h"
#include "MeshPartitionCollisionComponent.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionMeshData.h"

#include "MeshPartitionCollisionGeneration.generated.h"

// Support for generating collision from Mesh Partition meshes
namespace UE::MeshPartition::Collision
{
	UENUM()
	enum class EExperimentalCollisionSimplificationMethod
	{
		Cluster,
		QEM
	};

	USTRUCT()
	struct FExperimentalCollisionSimplificationSettings
	{
		GENERATED_BODY()

	public:

		// Whether to cut original mesh triangles along physical material boundaries. Otherwise, triangles will be assigned discretely to a material based on the average vertex weights.
		// Note this introduces additional triangles initially, but can create smoother, more-accurate material boundaries that can be better-simplified.
		UPROPERTY(EditAnywhere, Category = "Material Boundaries")
		bool bCutMeshAlongMaterialBoundaries = true;

		// When cutting material boundaries, tolerance distance at which to snap material boundary to existing geometry rather than cutting the mesh
		UPROPERTY(EditAnywhere, Category = "Material Boundaries", meta = (EditCondition = bCutMeshAlongMaterialBoundaries))
		float MaterialBoundaryCutSnapTolerance = 10.f;

		UPROPERTY(EditAnywhere, Category = "Simplification",
				  meta = (ToolTip = "Enable experimental collision simplification on the separate collision components"))
		bool bSimplifyCollision = false;

		UPROPERTY(EditAnywhere, Category = "Simplification")
		EExperimentalCollisionSimplificationMethod SimplifyMethod = EExperimentalCollisionSimplificationMethod::QEM;

		// Constrain how much simplification can move material boundaries away from their original positions
		UPROPERTY(EditAnywhere, Category = "Simplification", meta = (EditCondition = "SimplifyMethod==EExperimentalCollisionSimplificationMethod::QEM"))
		float MaterialBoundaryDistanceTolerance = 50.f;

		// If positive, set a target edge length
		UPROPERTY(EditAnywhere, Category = "Simplification")
		float EdgeLength = -1;

		// If positive, set a geometric error tolerance
		UPROPERTY(EditAnywhere, Category = "Simplification", meta = (EditCondition = "SimplifyMethod==EExperimentalCollisionSimplificationMethod::QEM"))
		float ErrorTolerance = 10;

		// Scale up the requested accuracy (error metric and/or measured edge length) by up to this amount for upward-facing surfaces
		UPROPERTY(EditAnywhere, Category = "Simplification")
		float LocalAccuracyScale = 2.5;

		// Min normal alignment angle vs Z-up, at which to finish scaling up simplifier accuracy, in degrees
		UPROPERTY(EditAnywhere, Category = "Simplification", meta = (ClampMin = 0, ClampMax = 180, Units = Degrees))
		float ScaleToMinNormalAngle = 26;

		// Max normal alignment angle vs Z-up, at which to start scaling up simplifier accuracy, in degrees
		UPROPERTY(EditAnywhere, Category = "Simplification", meta = (ClampMin=0, ClampMax=180, Units = Degrees))
		float ScaleFromMaxNormalAngle = 53;

		#if WITH_EDITOR
		void MESHPARTITIONEDITOR_API GatherDependencies(MeshPartition::IDependencyInterface& Dependencies) const;
		#endif
	};

	struct FMeshToCollisionSettings
	{
		UE::MeshPartition::Collision::FExperimentalCollisionSimplificationSettings SimplificationSettings;
		
		/** Physical material channels; vertex weight channels will be translated to per - triangle physical materials via this mapping */
		TArray<UE::MeshPartition::FPhysicalMaterialChannel> PhysicalMaterialChannels;
		
		/** Default physical material, to set if channels not found */
		UPhysicalMaterial* DefaultPhysicalMaterial = nullptr;

		/** Prioritize cooking speed over runtime speed */
		bool bFastCook = true;

		/** Turn off ActiveEdgePrecompute (This makes cooking faster, but will slow contact generation) */
		bool bDisableActiveEdgePrecompute = true;
	};

	void ConvertMeshToCollisionData(const FMeshData& Mesh, FMeshPartitionCollisionData& CollisionData, const FMeshToCollisionSettings& Settings);
} // namespace UE::MeshPartition::Collision
