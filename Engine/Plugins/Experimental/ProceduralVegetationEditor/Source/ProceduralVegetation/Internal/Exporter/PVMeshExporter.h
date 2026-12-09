// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"
#include "PVWindSettings.h"

#include "Helpers/PVExportProgressHelper.h"

#include "Params/PVExportParams.h"

struct FManagedArrayCollection;
struct FPVLODData;

class UPhysicsAsset;
class UPVExportEntry;
class UProceduralVegetation;
class UStaticMesh;
class USkeletalMesh;

namespace PV::Export
{
	enum class EExportResult
	{
		Success,
		Fail,
		Cancelled,
		Skipped
	};

	struct FPVExportOptions
	{
		bool bFastBuild = false;

		bool bTransactional = true;
		
		bool bShouldExportFoliage = true;
		bool bCreateFoliageBones = true;

		struct FNaniteSettings
		{
			bool bEnable = true;
			ENaniteShapePreservation ShapePreservation = ENaniteShapePreservation::None;
			bool bBuildAssemblies = true;
		} Nanite;

		bool bEnableCollision = true;
		EPVCollisionGeneration CollisionGeneration = EPVCollisionGeneration::AllGenerations;

		bool bAddDynamicWind = true;
		TObjectPtr<const UPVWindSettings> WindSettings = nullptr;

		TObjectPtr<UPhysicsAsset> PhysicsAsset = nullptr;
	};

	/** One level of detail to write, with its material list resolved to loadable slot paths. */
	struct FPVExportLODSource
	{
		const FPVLODData* LODData = nullptr;

		TArray<FSoftObjectPath> MaterialPaths;
	};

	/**
	 * Everything one Export node writes: the tier's original skeleton, its LOD chain, and the combined material list.
	 */
	struct FPVExportSource
	{
		const FManagedArrayCollection* OriginalSkeleton = nullptr;

		TArray<FPVExportLODSource> LODs;

		/** The combined slot table, in LOD 0's order first. */
		TArray<FSoftObjectPath> MaterialSlots;

		bool IsValid() const;
		int32 NumLODs() const;
	};

	/**
	 * Resolves a LOD chain into an export source, combining the per-LOD material lists in LOD order.
	 * @param	InOriginalSkeleton			The chain's original pre-meshing skeleton.
	 * @param	InLODs						The LODs to export, LOD 0 first. Must not be empty.
	 * @param	bInMergesFoliageGeometry	Whether foliage geometry is merged into the LOD meshes.
	 * @param	OutSource					Receives the resolved source. Left alone when this returns false.
	 * @return	bool						False when no LOD has both a skeleton and a mesh.
	 */
	bool BuildExportSource(
		const FManagedArrayCollection& InOriginalSkeleton,
		TConstArrayView<FPVLODData> InLODs,
		bool bInMergesFoliageGeometry,
		FPVExportSource& OutSource
	);

	/**
	 * Writes an export source's LOD chain, materials, collision and foliage into a static mesh.
	 * @param	ExportMesh          The mesh to write into. Its source models are resized to the source's LOD count.
	 * @param	Source              The resolved export source, as built by BuildExportSource.
	 * @param	ExportOptions       Collision, foliage and Nanite settings for this export.
	 * @param	OutModifiedPackages Receives any package created along the way, such as Nanite assembly parts.
	 * @param	OutWarnings         Receives warnings for the caller's message log.
	 * @param	ExportProgress      Per-LOD progress sink. Reporting a cancel stops the export.
	 * @return	bool				False when the export was cancelled or the mesh data could not be built.
	 */
	bool ExportToStaticMesh(
		const TObjectPtr<UStaticMesh> ExportMesh,
		const FPVExportSource& Source,
		const FPVExportOptions& ExportOptions,
		TArray<UPackage*>& OutModifiedPackages,
		TArray<FText>& OutWarnings,
		FPVLODProgressReporter& ExportProgress
	);

	/**
	 * Writes an export source's LOD chain, materials and foliage into a skeletal mesh, building its bones and skin weights.
	 * @param	ExportMesh			The mesh to write into. Its source models are resized to the source's LOD count.
	 * @param	Source				The resolved export source, as built by BuildExportSource.
	 * @param	ExportOptions		Foliage, foliage bone and Nanite settings for this export.
	 * @param	OutModifiedPackages	Receives any package created along the way, such as Nanite assembly parts.
	 * @param	OutWarnings			Receives warnings for the caller's message log.
	 * @param	ExportProgress		Per-LOD progress sink. Reporting a cancel stops the export.
	 * @return	bool				False when the export was cancelled or no usable bones could be built from the growth data.
	 */
	bool ExportToSkeletalMesh(
		const TObjectPtr<USkeletalMesh> ExportMesh,
		const FPVExportSource& Source,
		const FPVExportOptions& ExportOptions,
		TArray<UPackage*>& OutModifiedPackages,
		TArray<FText>& OutWarnings,
		FPVLODProgressReporter& ExportProgress
	);

	/**
	 * Writes one Export node's assets.
	 * @param	InProceduralVegetation	The asset the graph belongs to.
	 * @param	ExportEntry				The export node's settings, stats, skeleton and LOD chain.
	 * @param	OutCreatedAssets		Receives the package name of every asset written.
	 * @param	OutWarnings				Receives warnings for the caller's message log.
	 * @param	StatusReportCallback	Progress sink. Returning false cancels the export.
	 * @return	EExportResult			Success once every asset is written, Skipped when the asset replace policy skipped the export, and Fail or
	 *									Cancelled otherwise. Any package written before a non-Success result is cleaned up.
	 */
	EExportResult PROCEDURALVEGETATION_API ExportVegetationAsMesh(
		const TObjectPtr<UProceduralVegetation> InProceduralVegetation,
		const TObjectPtr<UPVExportEntry>& ExportEntry,
		TArray<FString>& OutCreatedAssets,
		TArray<FText>& OutWarnings,
		const FStatusReportCallback& StatusReportCallback
	);
}

#endif // WITH_EDITOR
