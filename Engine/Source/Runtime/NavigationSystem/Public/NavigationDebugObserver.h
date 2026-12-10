// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/IntPoint.h"
#include "Trace/Config.h"

class ANavigationData;
class ARecastNavMesh;
struct FNavigationDirtyArea;
struct FNavMeshDirtyTileElement;
struct FNavTileRef;

enum class ENavigationDebugTileState : uint8
{
	Queued,
	Running
};

/**
 * Optional observer of navigation data registration and navmesh generator work. All callbacks run on the game thread.
 * Navigation data and navmesh pointers passed to callbacks are never null.
 * Generator events for navigation data arrive between OnNavDataRegistered and OnNavDataRemoved.
 * Registration and removal callbacks exclude abstract navigation data.
 * Streaming and loading do not report tile changes. Tiles already in the mesh are readable at registration.
 */
class INavigationDebugObserver
{
public:
	virtual ~INavigationDebugObserver() = default;

	virtual void OnNavDataRegistered(ANavigationData* NavData) {}
	/** Called when registered navigation data is unregistered. */
	virtual void OnNavDataRemoved(ANavigationData* NavData) {}

	/**
	 * Called once before the generator releases or replaces the current mesh.
	 * Its tiles remain readable during this callback. Their removal emits no individual events.
	 */
	virtual void OnBeforeNavMeshReset(const ARecastNavMesh* NavMesh) {}

	/** Called once per dirty area that marks at least one tile. Area holds the requested bounds. */
	virtual void OnDirtyAreaMarked(const ARecastNavMesh* NavMesh, const FNavigationDirtyArea& Area, TConstArrayView<FIntPoint> MarkedTiles) {}

	/** Called before queuing work requested by navigation invokers. Already queued tiles may also be present. */
	virtual void OnInvokerTilesRequested(const ARecastNavMesh* NavMesh, TConstArrayView<FNavMeshDirtyTileElement> Tiles) {}

	/** Called when a tile enters the build queue. */
	virtual void OnTileQueued(const ARecastNavMesh* NavMesh, const FIntPoint& Tile) {}
	virtual void OnTileBuildStarted(const ARecastNavMesh* NavMesh, const FIntPoint& Tile) {}
	virtual void OnTileBuildFinished(const ARecastNavMesh* NavMesh, const FIntPoint& Tile, double ActiveBuildSeconds) {}
	/** Called when a queued or running tile build is dropped. */
	virtual void OnTileBuildCancelled(const ARecastNavMesh* NavMesh, const FIntPoint& Tile, ENavigationDebugTileState State) {}

	/** Called after the generator adds a built tile layer to the mesh. */
	virtual void OnTileAdded(const ARecastNavMesh* NavMesh, const FNavTileRef& TileRef) {}
	/** Called before the generator removes a tile layer from the mesh, while the tile is still readable. */
	virtual void OnTileRemoved(const ARecastNavMesh* NavMesh, const FNavTileRef& TileRef) {}
};

namespace UE::Navigation
{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	/** Returns the active observer, or nullptr. Game thread only. */
	NAVIGATIONSYSTEM_API INavigationDebugObserver* GetNavigationDebugObserver();
	/** Returns the active observer while NavData is registered, or nullptr. NavData must be non-null. Game thread only. */
	NAVIGATIONSYSTEM_API INavigationDebugObserver* GetNavigationDebugObserver(const ANavigationData* NavData);
#else
	inline INavigationDebugObserver* GetNavigationDebugObserver()
	{
		return nullptr;
	}

	inline INavigationDebugObserver* GetNavigationDebugObserver(const ANavigationData*)
	{
		return nullptr;
	}
#endif

	/** Game thread only. Returns false if another observer is active or the build has no tracing. */
	NAVIGATIONSYSTEM_API bool RegisterNavigationDebugObserver(INavigationDebugObserver& Observer);
	/** Game thread only; only the current owner can clear the observer. */
	NAVIGATIONSYSTEM_API void UnregisterNavigationDebugObserver(INavigationDebugObserver& Observer);
}
