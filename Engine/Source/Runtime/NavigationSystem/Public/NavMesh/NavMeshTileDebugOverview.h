// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/EnumClassFlags.h"
#include "NavMesh/RecastNavMesh.h"

/** Per-tile bits of one FNavMeshTileDebugOverview cell. The build-state bits read ARecastNavMesh, the others FRecastNavMeshGenerator. */
enum class ENavMeshTileDebugOverviewFlags : uint8
{
	None = 0,
	OutOfExtent = 1 << 0,	// Outside FNavMeshTileGridExtent (ARecastNavMesh::GetTileGridExtent).
	Built = 1 << 1,			// ENavMeshTileBuildState::Built: processed, with or without geometry.
	HasLayers = 1 << 2,		// dtNavMesh::getTileCountAt(x, y) > 0: the tile holds pool slots.
	Active = 1 << 3,		// Inside an invoker's generation radius (ActiveTileSet).
	Held = 1 << 4,			// Kept in the pool when invokers leave (ExistingTileSet).
	Pending = 1 << 5,		// Queued for a build (PendingDirtyTiles).
	Running = 1 << 6,		// A build task runs, or the tile is being built synchronously (RunningDirtyTiles, TileGeneratorSync).
	DeferredDirty = 1 << 7,	// Held or building tile with a dirty area waiting for the coverage drain or an invoker to rebuild it (DeferredDirtyTileSet).
};
ENUM_CLASS_FLAGS(ENavMeshTileDebugOverviewFlags)

/** A rectangle of tiles with one ENavMeshTileDebugOverviewFlags byte and one significance byte per tile, indexed by Window.ToIndex.
 *  ARecastNavMesh::GatherTileDebugOverview fills it on the game thread. */
struct FNavMeshTileDebugOverview
{
	FNavMeshTileGridExtent Window;

	/** False while progressive build is off (ARecastNavMesh::IsProgressiveBuildEnabled) or before the tile state grid has an extent;
	 *  Built and OutOfExtent are set only when true. */
	bool bHasBuildStates = false;

	TArray<uint8> Flags;
	TArray<uint8> Significance;	// FNavMeshTileSignificanceField values, 0 to MaxSignificance; empty while the field is not running.
	uint8 MaxSignificance = 0;	// FNavMeshTileSignificanceField::GetMaxSignificance; 0 while the field is not running.
};
