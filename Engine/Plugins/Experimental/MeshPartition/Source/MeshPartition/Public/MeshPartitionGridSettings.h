// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "MeshPartitionGridSettings.generated.h"

namespace UE::MeshPartition
{
struct IDependencyInterface;

/**
 * Grid configuration: cell size, 2D-vs-3D mode, and grid origin offset. Used when
 * generating WP-aligned section descriptors and regular subsection splits.
 *
 */
USTRUCT(BlueprintType)
struct FGridSettings
{
	GENERATED_BODY()

	// Cell size in unreal units. 0 means "no grid splitting" (single section descriptor).
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	uint32 CellSize = 0;

	// True when the grid collapses Z into a single column per X/Y cell (matches WP runtime LHGrid Is2D).
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	bool bIs2D = false;

	// World-space anchor of the grid (typically FFixedGridInfo::Origin). Consumers must shift
	// by the MeshPartition actor's LocalToWorld translation before snapping mesh-local bounds --
	// see GridHelpers::ComputeLocalAnchor.
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	FVector WorldOriginOffset = FVector::ZeroVector;

	// True when the grid is configured for grid-aligned section descriptors (CellSize > 0).
	// CellSize == 0 means "no grid" (single section descriptor, or WP grid resolution failed).
	bool IsGridSplit() const { return CellSize > 0; }

	MESHPARTITION_API void GatherDependencies(IDependencyInterface& InOutDependencies) const;
};

MESHPARTITION_API FArchive& operator<<(FArchive& Ar, FGridSettings& InOutSettings);
} // namespace UE::MeshPartition
