// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "NavigationPathfindingTarget.h"
#include "NavigationPathfindingTrace.h"
#include "NavigationStateModel.h"
#include "Templates/Function.h"

class FNavigationEventReadModel;

/** Why the recorded shape of a pathfind's polygon or link could not be shown. */
enum class EHistoricalGeometryReason : uint8
{
	Found,
	NavmeshNotRecorded,
	NavmeshRemoved,
	OtherWorld,
	AmbiguousLink,
	TileNotRecorded,
	TileOutsideWindow,
	NoSnapshot,
	ItemNotInSnapshot
};

struct FHistoricalGeometryResult
{
	EHistoricalGeometryReason Reason = EHistoricalGeometryReason::NavmeshNotRecorded;
	/** The polygon or link in the recorded tile; only valid when Reason is Found. */
	uint64 NavDataId = 0;
	FNavigationTileKey Tile;
	int32 PolygonIndex = INDEX_NONE;
	int32 LinkIndex = INDEX_NONE;
	/** The tile that holds the item, when it could be worked out from the recorded path. */
	TOptional<FIntPoint> TileCoordinate;
	/** The cursor state at the pathfind time that the hit belongs to. */
	FNavigationCursorState State;
};

struct FHistoricalItemMetadata
{
	TOptional<uint8> Area;
	TOptional<uint16> Flags;
	bool bInCorridor = false;
};

namespace UE::Navigation::Rewind
{
	/** Reads corridor metadata from the solve and other items' areas from the tile snapshot. */
	FHistoricalItemMetadata ReadHistoricalItemMetadata(const UE::Navigation::FPathfindingRecord* Query,
		const FNavigationTilePolygons& Polygons, int32 PolygonIndex, int32 LinkIndex = INDEX_NONE,
		int32 TraversalPointIndex = INDEX_NONE);

	/** The tile column a world location falls into on the recorded grid, or unset without a recorded grid. */
	TOptional<FIntPoint> GetTileCoordinate(const FNavigationCursorMesh& Mesh, const FVector& WorldLocation);

	/** Names why the shape is missing, with the tile coordinates when they are known. */
	FText GetHistoricalGeometryReasonText(const FHistoricalGeometryResult& Result);

	/** Finds the recorded polygon or link of a pathfind in the polygon snapshots valid at the pathfind's recording time. */
	FHistoricalGeometryResult FindHistoricalGeometry(FNavigationEventReadModel& Model,
		const UE::Navigation::FPathfindingRecord& Query, const FNavigationPathfindingTarget& Selected);
}
