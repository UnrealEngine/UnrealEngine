// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WorldPartition/WorldPartitionHandle.h"

class UWorld;
class UWorldPartition;
class ULevelStreaming;

namespace UE::MeshPartition
{
	class AMeshPartition;
	class UModifierComponent;
	struct FCompiledSectionBuildVariant;
	struct FModifierGroup;
}

namespace UE::MeshPartition::WorldPartitionHelpers
{
	/** Returns the cell size of a runtime partition grid, or 0 if the grid doesn't exist or isn't an LHGrid.
	 *  Passing NAME_None resolves to the main (first) grid. */
	uint32 GetGridCellSize(const UWorld* InWorld, FName InGridName);

	/**
	 * Resolves the WP grid cell size for a build variant by scanning its transformer pipeline.
	 * Finds the last FWPActorPropertiesTransformer, reads its RuntimeGrid name, and resolves the cell size.
	 * Fallback: if the named grid is not found, tries the main grid (NAME_None).
	 * Returns 0 if no WP transformer is found or no grid resolves.
	 */
	uint32 ResolveGridCellSizeFromPipeline(const MeshPartition::FCompiledSectionBuildVariant& InBuildVariant, const UWorld* InWorld);

	/** Estimated grid cell with its absolute world-space coordinate and bounding box. */
	struct FGridCellEstimate
	{
		FIntVector GridCellCoord;
		FBox CellBounds;
	};

	/** Computes per-cell bounds from a bounding box and cell size, using the same snapping as BuildSections.
	 *  Returns all cells that the bounds overlap (some may contain no actual geometry). */
	TArray<FGridCellEstimate> EstimateGridCells(const FBox& InGroupBounds, double InCellSize);

	TSet<ULevelStreaming*> LoadAllLevelInstances(UWorldPartition* WorldPartition, TSet<FWorldPartitionReference>& InOutActorRefs);

	void LoadAllActorsFromStreamingLevels(
		MeshPartition::FModifierGroup& InGroup,
		const AMeshPartition* InMegaMesh,
		UWorldPartition* WorldPartition,
		TSet<FWorldPartitionReference>& InOutActorRefs,
		TFunctionRef<void(AActor* Modifier, bool bIsInLevelInstance)> PerActorCallback,
		TFunctionRef<void(MeshPartition::UModifierComponent* Modifier, bool bIsInLevelInstance)> PerModifierCallback);

	void LoadGroupModifiersViaWorldPartitionRef(MeshPartition::FModifierGroup& InGroup, UWorldPartition* InWorldPartition, TSet<FWorldPartitionReference>& OutActorRefs);

	void LoadAllRelevantMegaMeshActors(MeshPartition::FModifierGroup& InGroup, const AMeshPartition* InMegaMesh, TSet<FWorldPartitionReference>& OutActorRefs, TFunctionRef<void(AActor* Modifier, bool bIsInLevelInstance)> PerActorCallback, TFunctionRef<void(MeshPartition::UModifierComponent* Modifier, bool bIsInLevelInstance)> PerModifierCallback);
}