// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"

struct FManagedArrayCollection;
struct FPVLODData;

class UPVExportEntry;
class UProceduralVegetation;
class UStaticMesh;

namespace PV::Export
{
	struct FPVExportOptions;
	enum class EExportMeshStage : int32;
	class FExportProgressHandler;
	typedef TFunction<bool(const FText& Stage, float Progress)> FStatusReportCallback;

	enum class EExportResult
	{
		Success,
		Fail,
		Cancelled,
		Skipped
	};

	class FPVLODProgressReporter
	{
	public:
		FPVLODProgressReporter(FExportProgressHandler& InHandler, const FStatusReportCallback& InStatusReportCallback);

		~FPVLODProgressReporter();

		UE_NONCOPYABLE(FPVLODProgressReporter)

		void SetNumLODs(int32 InNumLODs);

		void BeginLOD(int32 InLODIndex);

		void UpdateStage(EExportMeshStage InStage, float InInitialStageProgress = 0.0f);

		bool UpdateStageProgress(float InStageProgress);

	private:
		bool ReportProgress(const FText& InStageText, float InStageProgress);

		FExportProgressHandler& Handler;
		FStatusReportCallback StatusReportCallback;

		int32 NumLODs = 1;
		int32 CurrentLODIndex = 0;
		float ReportedProgress = 0.0f;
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
	 * @param InOriginalSkeleton The chain's original pre-meshing skeleton.
	 * @param InLODs             The LODs to export, LOD 0 first. Must not be empty.
	 * @param bInMergesFoliageGeometry Whether foliage geometry is merged into the LOD meshes.
	 * @param OutSource          Receives the resolved source. Left alone when this returns false.
	 * @return False when no LOD has both a skeleton and a mesh.
	 */
	bool BuildExportSource(
		const FManagedArrayCollection& InOriginalSkeleton,
		TConstArrayView<FPVLODData> InLODs,
		bool bInMergesFoliageGeometry,
		FPVExportSource& OutSource
	);

	bool ExportToStaticMesh(
		const TObjectPtr<UStaticMesh> ExportMesh,
		const FPVExportSource& Source,
		const FPVExportOptions& ExportOptions,
		TArray<UPackage*>& OutModifiedPackages,
		TArray<FText>& OutWarnings,
		FPVLODProgressReporter& ExportProgress
	);

	/**
	 * Writes one Export node's assets.
	 * @param InProceduralVegetation The asset the graph belongs to.
	 * @param ExportEntry            The export node's settings, stats, skeleton and LOD chain.
	 * @param OutCreatedAssets       Receives the package name of every asset written.
	 * @param OutWarnings            Receives warnings for the caller's message log.
	 * @param StatusReportCallback   Progress sink. Returning false cancels the export.
	 */
	EExportResult PROCEDURALVEGETATION_API ExportCollectionAsMesh(
		const TObjectPtr<UProceduralVegetation> InProceduralVegetation,
		const TObjectPtr<UPVExportEntry>& ExportEntry,
		TArray<FString>& OutCreatedAssets,
		TArray<FText>& OutWarnings,
		const FStatusReportCallback& StatusReportCallback
	);
}

#endif // WITH_EDITOR
