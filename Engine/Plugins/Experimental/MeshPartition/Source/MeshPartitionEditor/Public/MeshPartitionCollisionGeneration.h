// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	enum class ECollisionSimplificationMethod
	{
		Cluster,
		QEM
	};

	// How different collision accuracy scale factors (from weight maps and surface normals) should be combined
	UENUM()
	enum class EAccuracyScaleCombine
	{
		// Use whichever scale asks for more accuracy
		MostAccurate,
		// Use whichever scale asks for less accuracy
		LeastAccurate,
		// Multiply the two, so they compound
		Multiply
	};

	USTRUCT()
	struct FCollisionSimplificationSettings
	{
		GENERATED_BODY()

	public:

		// Whether to cut original mesh triangles along physical material boundaries. Otherwise, triangles will be assigned discretely to a material based on the average vertex weights.
		// Note this introduces additional triangles initially, but can create smoother, more-accurate material boundaries that can be better-simplified.
		UPROPERTY(EditAnywhere, Category = "Material Boundaries")
		bool bCutMeshAlongMaterialBoundaries = true;

		// When cutting material boundaries, tolerance distance at which to snap material boundary to existing geometry rather than cutting the mesh
		UPROPERTY(EditAnywhere, Category = "Material Boundaries", meta = (Units = "cm", EditCondition = bCutMeshAlongMaterialBoundaries))
		float MaterialBoundaryCutSnapTolerance = 10.f;

		UPROPERTY(EditAnywhere, Category = "Simplification",
				  meta = (ToolTip = "Enable collision simplification on the separate collision components"))
		bool bSimplifyCollision = false;

		UPROPERTY(EditAnywhere, Category = "Simplification")
		ECollisionSimplificationMethod SimplifyMethod = ECollisionSimplificationMethod::QEM;

		// Constrain how much simplification can move material boundaries away from their original positions
		UPROPERTY(EditAnywhere, Category = "Simplification", meta = (Units = "cm", EditCondition = "SimplifyMethod==ECollisionSimplificationMethod::QEM"))
		float MaterialBoundaryDistanceTolerance = 50.f;

		// If positive, set a geometric error tolerance
		UPROPERTY(EditAnywhere, Category = "Simplification", meta = (Units = "cm", EditCondition = "SimplifyMethod==ECollisionSimplificationMethod::QEM"))
		float ErrorTolerance = 10.f;

		// Whether to override ErrorTolerance for edges fully below WorldZThreshold with a constant (unscaled) ErrorToleranceBelowWorldZ value
		UPROPERTY(EditAnywhere, Category = "Simplification", meta = (EditCondition = "SimplifyMethod==ECollisionSimplificationMethod::QEM"))
		bool bOverrideErrorToleranceBelowWorldZ = false;

		// World-space Z (height) below which ErrorToleranceBelowWorldZ replaces ErrorTolerance
		UPROPERTY(EditAnywhere, Category = "Simplification", meta = (Units = "cm", EditCondition = "SimplifyMethod==ECollisionSimplificationMethod::QEM && bOverrideErrorToleranceBelowWorldZ"))
		float WorldZThreshold = 0.f;

		// Override geometric error tolerance applied below WorldZThreshold. Scaled by density weight channel, but not ScaleAccuracyViaNormal settings.
		UPROPERTY(EditAnywhere, Category = "Simplification", meta = (Units = "cm", ClampMin = 0, EditCondition = "SimplifyMethod==ECollisionSimplificationMethod::QEM && bOverrideErrorToleranceBelowWorldZ"))
		float ErrorToleranceBelowWorldZ = 50.f;

		// If positive, set a target edge length
		UPROPERTY(EditAnywhere, Category = "Simplification", meta = (Units = "cm"))
		float EdgeLength = -1.f;


		// Whether to scale requested collision accuracy (error tolerance / edge length) locally based on surface normal's alignment with a target direction (e.g. to favor accuracy on 'walkable' surfaces)
		UPROPERTY(EditAnywhere, Category = "Simplification")
		bool bScaleAccuracyViaNormal = true;

		// Scale up the requested accuracy (error metric and/or measured edge length) by up-to this amount for surfaces w/ normal aligned to ScaleAccuracyNormalDirection
		UPROPERTY(EditAnywhere, Category = "Simplification|ScaleAccuracy", meta = (EditCondition="bScaleAccuracyViaNormal"))
		float LocalAccuracyScale = 2.5f;

		// Min normal alignment angle vs ScaleAccuracyNormalDirection, at which to finish scaling up simplifier accuracy, in degrees
		UPROPERTY(EditAnywhere, Category = "Simplification|ScaleAccuracy", meta = (EditCondition = "bScaleAccuracyViaNormal", ClampMin = 0, ClampMax = 180, Units = Degrees))
		float ScaleToMinNormalAngle = 26.f;

		// Max normal alignment angle vs ScaleAccuracyNormalDirection, at which to start scaling up simplifier accuracy, in degrees
		UPROPERTY(EditAnywhere, Category = "Simplification|ScaleAccuracy", meta = (EditCondition = "bScaleAccuracyViaNormal", ClampMin=0, ClampMax=180, Units = Degrees))
		float ScaleFromMaxNormalAngle = 53.f;

		// The normal direction that should have highest accuracy
		UPROPERTY(EditAnywhere, Category = "Simplification|ScaleAccuracy", meta = (EditCondition = "bScaleAccuracyViaNormal"))
		FVector3d ScaleAccuracyNormalDirection = FVector(0., 0., 1.);


		// Whether to scale the requested collision accuracy (error tolerance or edge length) by the weights of a channel
		UPROPERTY(EditAnywhere, Category = "Simplification")
		bool bUseDensityWeightChannel = false;

		// Channel whose weights drive the collision density
		UPROPERTY(EditAnywhere, Category = "Simplification|DensityWeightChannel", meta = (EditCondition = "bUseDensityWeightChannel", NoResetToDefault))
		FName DensityWeightChannelName;

		// Accuracy scale where the channel weight is 0; values above 1 increase accuracy and less than 1 decrease
		UPROPERTY(EditAnywhere, Category = "Simplification|DensityWeightChannel", meta = (EditCondition = "bUseDensityWeightChannel", ClampMin = 0.01, UIMin = "0.25", UIMax = "4.0"))
		float AccuracyScaleAtZeroWeight = 1.f;

		// Accuracy scale where the channel weight is 1, interpolated linearly from AccuracyScaleAtZeroWeight
		UPROPERTY(EditAnywhere, Category = "Simplification|DensityWeightChannel", meta = (EditCondition = "bUseDensityWeightChannel", ClampMin = 0.01, UIMin = "0.25", UIMax = "4.0"))
		float AccuracyScaleAtFullWeight = 2.f;

		// How this channel's accuracy scale resolves against the normal-based one. No effect unless a normal-based scale is also active.
		UPROPERTY(EditAnywhere, Category = "Simplification|DensityWeightChannel", meta = (EditCondition = "bUseDensityWeightChannel"))
		EAccuracyScaleCombine CombineWithNormalScale = EAccuracyScaleCombine::MostAccurate;


		// Fraction to move simplified collision outward on steep surfaces (walls) toward containing the original surface.
		// 0 = no movement, 1 = attempt to fully contain the surface. Does not move collision at the mesh boundary.
		UPROPERTY(EditAnywhere, Category = "Simplification", meta = (ClampMin = 0, ClampMax = 1))
		float ContainSurfaceAmount = 0.f;

		// Angle where outward movement starts to fade in (in degrees, between surface normal and mesh partition +Z)
		UPROPERTY(EditAnywhere, Category = "Simplification|ContainSurface", meta = (EditCondition = "ContainSurfaceAmount > 0", ClampMin = 0, ClampMax = 180, Units = Degrees))
		float ContainSurfaceFadeInFromNormalAngle = 45.f;

		// Angle where outward movement reaches the full ContainSurfaceAmount (in degrees, between surface normal and mesh partition +Z)
		UPROPERTY(EditAnywhere, Category = "Simplification|ContainSurface", meta = (EditCondition = "ContainSurfaceAmount > 0", ClampMin = 0, ClampMax = 180, Units = Degrees))
		float ContainSurfaceFadeInToNormalAngle = 60.f;

		// Angle where outward movement starts to fade out, for overhangs and ceilings (in degrees, between surface normal and mesh partition +Z)
		UPROPERTY(EditAnywhere, Category = "Simplification|ContainSurface", meta = (EditCondition = "ContainSurfaceAmount > 0", ClampMin = 0, ClampMax = 180, Units = Degrees))
		float ContainSurfaceFadeOutFromNormalAngle = 100.f;

		// Angle where outward movement stops (in degrees, between surface normal and mesh partition +Z)
		UPROPERTY(EditAnywhere, Category = "Simplification|ContainSurface", meta = (EditCondition = "ContainSurfaceAmount > 0", ClampMin = 0, ClampMax = 180, Units = Degrees))
		float ContainSurfaceFadeOutToNormalAngle = 130.f;

		// Limit on how far collision moves outward. Also the distance from collision within which it looks for surface to contain.
		UPROPERTY(EditAnywhere, Category = "Simplification|ContainSurface", meta = (EditCondition = "ContainSurfaceAmount > 0", ClampMin = 0, Units = "cm"))
		float ContainSurfaceMaxOffset = 20.f;

		// Target distance in front of the original surface that collision moves toward (before scaling down by ContainSurfaceAmount and angle-based fading).
		// E.g. with ContainSurfaceAmount=1, collision on walls attempts to just contain the surface at 0, and to stay at least 5 cm in front of it at 5.
		// Counts toward ContainSurfaceMaxOffset.
		UPROPERTY(EditAnywhere, Category = "Simplification|ContainSurface", meta = (EditCondition = "ContainSurfaceAmount > 0", ClampMin = 0, Units = "cm"))
		float ContainSurfaceMargin = 0.f;

		// Whether the channel is set to something that would actually change the result
		bool HasDensityWeightEffect() const
		{
			return bUseDensityWeightChannel && (AccuracyScaleAtZeroWeight != 1.f || AccuracyScaleAtFullWeight != 1.f);
		}

		// Accuracy scale requested by a single vertex weight
		float GetAccuracyScaleForWeight(float InWeight) const
		{
			const float Scale = FMath::Lerp(AccuracyScaleAtZeroWeight, AccuracyScaleAtFullWeight, FMath::Clamp(InWeight, 0.f, 1.f));
			// Scale must be above zero; negative tolerance would disable tolerance in simplifier
			return FMath::Max(Scale, UE_KINDA_SMALL_NUMBER);
		}

		#if WITH_EDITOR
		void MESHPARTITIONEDITOR_API GatherDependencies(MeshPartition::IDependencyInterface& Dependencies) const;
		#endif
	};

	struct FMeshToCollisionSettings
	{
		UE::MeshPartition::Collision::FCollisionSimplificationSettings SimplificationSettings;
		
		/** Physical material channels; vertex weight channels will be translated to per - triangle physical materials via this mapping */
		TArray<UE::MeshPartition::FPhysicalMaterialChannel> PhysicalMaterialChannels;
		
		/** Default physical material, to set if channels not found */
		UPhysicalMaterial* DefaultPhysicalMaterial = nullptr;

		/** Prioritize cooking speed over runtime speed */
		bool bFastCook = true;

		/** Turn off ActiveEdgePrecompute (This makes cooking faster, but will slow contact generation) */
		bool bDisableActiveEdgePrecompute = true;

		/** Local-to-world transform of the collision mesh, used to evaluate world-Z-based simplification settings. */
		FTransform LocalToWorld = FTransform::Identity;
	};

	void MESHPARTITIONEDITOR_API ConvertMeshToCollisionData(const FMeshData& Mesh, FMeshPartitionCollisionData& CollisionData, const FMeshToCollisionSettings& Settings);
} // namespace UE::MeshPartition::Collision
