// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#define UE_API PACKEDMESH_API

class UPackedMesh;
struct FNavigationElement;

namespace verse
{
	class mesh_component;
}

/**
 * A packed mesh component drops its batch render states when it uninitializes or re-initializes, possibly long before it is
 * destroyed. A state that the rendering thread can still reach (its primitive removal is still queued), or that PSO
 * precaching can still call back into, is retired instead of deleted: it waits in a game thread queue, past its component
 * if need be, and is freed on a later frame once nothing can reach it. This spares the render flush that deleting it would
 * need, which entity streaming would otherwise pay for every packed mesh of a cell in one frame. In the editor every dropped
 * state is retired, even one nothing can reach: the editor object cache may still hold a notification queued with its
 * address, which it dereferences when it drains its queue.
 */
namespace UE::SceneGraph::PackedMesh
{
	/** Frees the retired batch render states nothing can reach anymore. Runs every frame while any is left. Game thread only. */
	UE_API void ReleaseRetiredBatchRenderStates();

	/**
	 * Flushes the rendering thread, then frees every retired batch render state, except one that PSO precaching may still
	 * call back into, which is leaked rather than freed under it. Called by ShutdownRetiredBatchRenderStates; exported for
	 * specs. Game thread only.
	 */
	UE_API void ReleaseAllRetiredBatchRenderStates();

	/**
	 * For module shutdown, after which no per-frame release runs: releases every retired batch render state as
	 * ReleaseAllRetiredBatchRenderStates does, then stops retiring. A batch render state dropped from then on is freed at
	 * once, after a render flush when the rendering thread can still reach it, or leaked when PSO precaching may still call
	 * back into it. Game thread only.
	 */
	UE_API void ShutdownRetiredBatchRenderStates();

	/**
	 * A packed mesh component's batch body owners live as long as its implementation, unless a re-initialization frees the
	 * implementation while the component lives on (it resolved another asset class, or none): engine code can keep a raw
	 * pointer to a body owner (a character's movement base) and only checks it through the component, so those owners are
	 * retired, answering as bodiless, until the garbage collection that reclaims the component frees them.
	 *
	 * For module shutdown, after which no garbage collection releases them: frees every retired body owner, then stops
	 * retiring. A body owner dropped from then on is freed at once. Game thread only.
	 */
	UE_API void ShutdownRetiredBodyInstanceOwners();

#if WITH_AUTOMATION_WORKER
	/** Number of retired batch render states not freed yet. Exposed for specs and debugging. Game thread only. */
	UE_API int32 GetNumRetiredBatchRenderStates();

	/** Number of retired batch body owners not freed yet. Exposed for specs. Game thread only. */
	UE_API int32 GetNumRetiredBodyInstanceOwnersForTest();

	/** Undoes ShutdownRetiredBatchRenderStates, so dropped batch render states retire again. Exposed for specs, which cannot unload the module. Game thread only. */
	UE_API void ResetRetiredBatchRenderStatesShutdownForTest();

	/**
	 * Marks every batch render state of Component, retired ones included, as awaiting the PSO precache deferred to the commit
	 * of an enclosing transaction, or clears that mark. Exposed for specs: the editor never defers it. Game thread only.
	 */
	UE_API void SetBatchPSOPrecacheDispatchPending(verse::mesh_component& Component, bool bPending);

	/**
	 * Runs on every retired batch render state of Component what the commit of a deferred PSO precache runs on it: the
	 * batch's precache parameter setup, then its request collection. Returns the number of retired states it ran on.
	 * Exposed for specs: the editor never defers the precache, nor collects the requests on its own. Game thread only.
	 */
	UE_API int32 RunDeferredPSOPrecacheOnRetiredBatchRenderStates(verse::mesh_component& Component);

	/**
	 * Runs exactly the production dedup check for a material property named PropertyName that still fails to resolve to a
	 * unique slot of PackedMesh, given the property's current resolution state as bUnresolved: when bUnresolved is true, this
	 * both answers whether the warning should be posted now and records the (PackedMesh, PropertyName) key, so the next real
	 * call for that property will not warn. Exposed for specs: reaching this cache through a live Verse-generated property
	 * would need a fixture built against a specific bake, which the cache logic itself does not depend on. Game thread only.
	 */
	UE_API bool ShouldReportUnresolvedMaterialPropertyForTest(const UPackedMesh& PackedMesh, FName PropertyName, bool bUnresolved);

	/**
	 * Number of times any FPackedMeshBatchPhysicsState::CreateBodies has run since the last reset. Exposed for specs
	 * to prove an update that should leave a batch's bodies alone (a plain move, or a collision setting toggle on a
	 * batch that was not actually stale) did not destroy and recreate them instead. Game thread only.
	 */
	UE_API int32 GetNumPhysicsStateRebuildsForTest();

	/** Resets the counter GetNumPhysicsStateRebuildsForTest reads back to zero. Game thread only. */
	UE_API void ResetNumPhysicsStateRebuildsForTest();

	/**
	 * A copy of the navigation element the batch at BatchIndex of Component has registered, built from the same snapshot,
	 * or nullptr when the batch has none. Exposed for specs, which cannot reach the navigation repository: they run the
	 * element's export delegates. Game thread only.
	 */
	UE_API TSharedPtr<FNavigationElement> MakeBatchNavigationElementForTest(verse::mesh_component& Component, int32 BatchIndex);

	/**
	 * Number of instance transforms the batch at BatchIndex of Component keeps for its navigation export, 0 when it keeps
	 * none. Exposed for specs: a batch that can never affect navigation while its bodies exist keeps no copy. Game thread only.
	 */
	UE_API int32 GetNumBatchNavigationInstancesForTest(verse::mesh_component& Component, int32 BatchIndex);

	/**
	 * Sets the callback a packed mesh component runs each time it adds a batch's physics state while it enters the physics
	 * scene, with that batch's index, or clears it with an empty function. Exposed for specs: reading a later batch's body
	 * setup there can complete the compile of a part an earlier, deferred batch shares, and a spec cannot otherwise reach
	 * that point. Game thread only.
	 */
	UE_API void SetPhysicsStateCreatedCallbackForTest(TFunction<void(int32 BatchIndex)> Callback);
#endif // WITH_AUTOMATION_WORKER
}

#undef UE_API
