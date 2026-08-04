// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

#include "MeshDescription.h"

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

		/** Flat-sheet thickness (m) used for leaf mass only when LeafArealDensity <= 0. */
		float LeafThicknessFallback = 0.01f;

		/** Leaf mass per unit surface area (kg/m^2); real foliage ~0.1-0.3. Leaf mass = this x leaf area.
		 *  Set <= 0 to fall back to Density x LeafThicknessFallback. */
		float LeafArealDensity = 0.6f;

		/**
		 * Aerodynamic drag area is approximately the projected frontal area in the wind direction,
		 * not the total mesh surface area. Triangulated foliage tends to overcount: leaf cards
		 * are double-sided, branch clusters present a smaller silhouette than their wrapping area.
		 * Multiply integrated surface area by this factor to approximate projected drag area.
		 * Typical: 0.25-0.5 for sparse foliage, 0.10-0.20 for dense clusters.
		 */
		float SurfaceToProjectedAreaScale = 0.30f;

		/**
		 * Nominal cross-section radius (meters) used to FLOOR a bone's mass. Bones that own no (or
		 * negligible) skinned geometry -- common for intermediate/helper bones in a dense skeleton, which
		 * are never the dominant skin influence on any triangle -- would otherwise get zero mass, hence
		 * zero inertia and zero stiffness, turning them into free hinges that let their entire child
		 * sub-chain whip in the wind. The floor treats such a bone as a thin rod of this radius over its
		 * length (mass = Density * pi * r^2 * BoneLength) so it gets light-twig stiffness. Bones with real
		 * geometry exceed the floor and are unaffected. 0 disables the floor.
		 */
		float MinBoneCrossSectionRadius = 0.005f;  // 5 mm

		/**
		 * Toggle for folding Nanite assembly geometry into the bake. When false, AssemblySnapshot is
		 * ignored entirely: every bone's mass/drag/COM/CoP come from the base mesh only (useful to
		 * isolate base-mesh behaviour). This field is part of the DDC key hash, so flipping it
		 * re-bakes automatically.
		 */
		bool bIncludeAssemblyGeometry = true;
	};

	/**
	 * Deep copy of one Nanite assembly part's source geometry, captured on the game thread so the
	 * worker-thread bake never touches the referenced UObject.
	 */
	struct FMeshAssemblyPartGeometry
	{
		/** Copy of the part mesh's LOD0 Mesh Description (owned; the source UObject may be GC'd afterward). */
		FMeshDescription MeshDescription;
	};

	/**
	 * One placed instance of an assembly part, resolved into the base mesh's component space and
	 * attached to a single skeleton bone.
	 */
	struct FMeshAssemblyNodeInstance
	{
		/** Index into FMeshAssemblySnapshot::Parts of the geometry this node instances. */
		int32 PartIndex = INDEX_NONE;

		/** Bone in the base mesh's RefSkeleton this node's mass/area is attributed to (dominant influence). */
		int32 OwnerBoneIndex = INDEX_NONE;

		/** Part-local -> base-mesh component space. Folds in the node transform and, for BoneRelative
		 *  nodes, the weighted component-space bind pose. Multiplying part vertices through this lands
		 *  them in the same space the base-mesh analysis integrates in. */
		FMatrix44f PartToComponent = FMatrix44f::Identity;
	};

	struct FMeshAssemblySnapshot
	{
		TArray<FMeshAssemblyPartGeometry> Parts;
		TArray<FMeshAssemblyNodeInstance> Nodes;

		bool IsEmpty() const { return Nodes.IsEmpty(); }
	};

	/**
	 * Build a game-thread snapshot of a skeletal mesh's Nanite assembly geometry for later
	 * worker-thread integration.
	 *
	 * MUST be called on the game thread: it reads the mesh's cached assembly reference meshes and
	 * copies their source Mesh Descriptions. Callers must have already ensured the mesh and its
	 * assembly dependencies have finished compiling (see USkeletalMesh::HasAnyDependenciesCompiling).
	 *
	 * @param Mesh         The base skeletal mesh whose NaniteAssemblyData is gathered.
	 * @param OutSnapshot  Filled with per-part geometry and per-node placement. Left empty (and true is
	 *                     returned) when the mesh has no assembly data.
	 * @param OutError     Optional human-readable error string when the function returns false.
	 * @return             True on success (including the no-assembly case). False if a referenced part
	 *                     mesh is missing or lacks source geometry.
	 */
	bool GatherAssemblyGeometry(
		const USkeletalMesh* Mesh,
		FMeshAssemblySnapshot& OutSnapshot,
		FString* OutError = nullptr);

	/**
	 * Analyze a skeletal mesh's source geometry (Mesh Description) and produce per-bone
	 * physics data.
	 *
	 * Each vertex is assigned to its dominant bone via skin weights. Triangles count toward
	 * a bone if at least two of their vertices are dominantly weighted to it. Per-bone mass,
	 * surface area, and centroids are integrated from those triangles.
	 *
	 * The base mesh (trunk/branches) is treated as solid wood: mass comes from signed-volume
	 * integration. When an assembly snapshot is supplied, each Nanite assembly node's rigid
	 * geometry is folded into its owner bone's accumulators as thin-sheet leaf mass (area x
	 * LeafArealDensity) instead -- canopy/card geometry is open and thin, so signed-volume
	 * integration on it would give near-zero mass (a massless sail) rather than real leaf mass.
	 * The split is by geometry source (base mesh vs. assembly), not by material slot: assets
	 * don't name their material slots for classification, so a per-slot lookup never engaged.
	 *
	 * @param Mesh             The mesh to analyze. Must have source data (Mesh Description) for LOD0.
	 * @param Settings         Density and clustering thresholds.
	 * @param OutBoneData      Per-bone physics data, sized to RefSkeleton.GetNum().
	 * @param AssemblySnapshot Optional game-thread snapshot of Nanite assembly geometry (see
	 *                         GatherAssemblyGeometry). Null or empty bakes the base mesh only.
	 * @param OutError         Optional human-readable error string when the function returns false.
	 * @return             True on success, false if the mesh is missing source data or has no
	 *                     valid bones.
	 */
	bool AnalyzeSkeletalMesh(
		const USkeletalMesh* Mesh,
		const FMeshAnalyzerSettings& Settings,
		TArray<FDynamicWindMeshBoneData>& OutBoneData,
		const FMeshAssemblySnapshot* AssemblySnapshot = nullptr,
		FString* OutError = nullptr);
}

#endif // WITH_EDITOR
