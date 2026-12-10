// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	GarbageCollectionInternal.h: Unreal realtime garbage collection internal helpers
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "Stats/Stats.h"
#include "UObject/Object.h"
#include "UObject/GarbageCollection.h"
#include "UObject/GCScopeLock.h"

#include "GarbageCollectionInternal.generated.h"

extern FGCCSyncObject* GGCSingleton;

/** Returns true if GC wants to run */
FORCEINLINE bool IsGarbageCollectionWaiting()
{
	return GGCSingleton->IsGCWaiting();
}

namespace UE::GC::Private
{
	/**
	 * Marks a cluster root as reachable while incremental reachability analysis is in progress and makes the next iteration process the cluster's
	 * references (referenced clusters and mutable objects) even if the root was already reachable, because objects were added to the cluster.
	 */
	void MarkClusterAsReachableDuringIncrementalReachability(FUObjectItem* ClusterRootItem);

	/**
	 * Marks everything a reachable cluster that is being dissolved references (referenced clusters, mutable objects and cells) as reachable while
	 * incremental reachability analysis is in progress. The cluster's references may not have been processed yet (its root may still be queued) and
	 * once the cluster is gone nothing would process them. Like the GC barrier, it only queues what isn't reachable yet so if the cluster has already
	 * been processed it's just a flag check per reference. Runs in the open: marking more than needed if a transaction aborts is harmless.
	 */
	AUTORTFM_OPEN void MarkDissolvedClusterReferencesAsReachableDuringIncrementalReachability(const FUObjectCluster& Cluster);
}

/** Dummy class to represent GC barrier inside of GC history object graph */
UCLASS(Transient)
class UGCBarrier : public UObject
{
    GENERATED_BODY()
public:
};