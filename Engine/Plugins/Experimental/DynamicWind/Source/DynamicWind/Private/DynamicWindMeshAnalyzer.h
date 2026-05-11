// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

class USkeletalMesh;
struct FDynamicWindMeshBoneData;

namespace UE::DynamicWind
{
	/**
	 * Settings for analyzing a skeletal mesh.
	 *
	 * Density and the leaf-thickness fallback are content authoring concerns; surface this as
	 * a per-asset settings struct in editor UI later. For now, defaults are reasonable for
	 * generic foliage.
	 */
	struct FMeshAnalyzerSettings
	{
		/** Bulk density used to derive mass from cluster volume (kg/m^3). Generic hardwood ~700. */
		float Density = 700.0f;

		/** Vertex must have at least this skin weight on its dominant bone to count toward that bone's cluster. */
		float MinDominantWeight = 0.0f;

		/**
		 * For thin / open clusters (leaf cards) where signed-volume integration produces near-zero
		 * volume, treat the cluster as a flat sheet of this thickness (meters) to estimate mass.
		 */
		float LeafThicknessFallback = 0.01f;

		/**
		 * Aerodynamic drag area is approximately the projected frontal area in the wind direction,
		 * not the total mesh surface area. Triangulated foliage tends to overcount: leaf cards
		 * are double-sided, branch clusters present a smaller silhouette than their wrapping area.
		 * Multiply integrated surface area by this factor to approximate projected drag area.
		 * Typical: 0.25-0.5 for sparse foliage, 0.10-0.20 for dense clusters.
		 */
		float SurfaceToProjectedAreaScale = 0.30f;
	};

	/**
	 * Analyze a skeletal mesh's source geometry (Mesh Description) and produce per-bone
	 * physics data.
	 *
	 * Each vertex is assigned to its dominant bone via skin weights. Triangles count toward
	 * a bone if at least two of their vertices are dominantly weighted to it. Per-bone mass,
	 * surface area, and centroids are integrated from those triangles.
	 *
	 * @param Mesh         The mesh to analyze. Must have source data (Mesh Description) for LOD0.
	 * @param Settings     Density and clustering thresholds.
	 * @param OutBoneData  Per-bone physics data, sized to RefSkeleton.GetNum().
	 * @param OutError     Optional human-readable error string when the function returns false.
	 * @return             True on success, false if the mesh is missing source data or has no
	 *                     valid bones.
	 */
	bool AnalyzeSkeletalMesh(
		const USkeletalMesh* Mesh,
		const FMeshAnalyzerSettings& Settings,
		TArray<FDynamicWindMeshBoneData>& OutBoneData,
		FString* OutError = nullptr);
}

#endif // WITH_EDITOR
