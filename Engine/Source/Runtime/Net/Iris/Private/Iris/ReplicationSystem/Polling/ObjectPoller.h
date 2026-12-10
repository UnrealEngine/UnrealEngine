// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Net/Core/NetBitArray.h"
#include "Iris/Core/NetChunkedArray.h"

// Forward declarations
class UObjectReplicationBridge;
template <typename T> struct TObjectPtr;

namespace UE::Net
{
	class FNetRefHandle;

	typedef uint32 FInternalNetRefIndex;

	namespace Private
	{
		class FReplicationSystemInternal;
		class FNetRefHandleManager;
		class FNetStatsContext;
		class FPushModelValidationCollector;
	}
}

namespace UE::Net::Private
{

/** Class that holds the required information needed to execute the poll phase on one or multiple replicated objects. */
class FObjectPoller
{
	friend class FReplicationPollTask;

public:

	/** Holds statistics on how the polling went */
	struct FPreUpdateAndPollStats
	{
		uint32 PreUpdatedObjectCount = 0;
		uint32 PolledObjectCount = 0;
		uint32 SkippedObjectCount = 0;
		uint32 PolledReferencesObjectCount = 0;
		uint32 PushModelValidatedObjectCount = 0;
		uint32 PushModelRepairedObjectCount = 0;

		void Accumulate(const FPreUpdateAndPollStats& StatsToAdd)
		{
			PreUpdatedObjectCount += StatsToAdd.PreUpdatedObjectCount;
			PolledObjectCount += StatsToAdd.PolledObjectCount;
			SkippedObjectCount += StatsToAdd.SkippedObjectCount;
			PolledReferencesObjectCount += StatsToAdd.PolledReferencesObjectCount;
			PushModelValidatedObjectCount += StatsToAdd.PushModelValidatedObjectCount;
			PushModelRepairedObjectCount += StatsToAdd.PushModelRepairedObjectCount;
		}
	};

	struct FInitParams
	{
		FReplicationSystemInternal* ReplicationSystemInternal = nullptr;
		UObjectReplicationBridge* ObjectReplicationBridge = nullptr;
	};

public:

	FObjectPoller(const FInitParams& InitParams);

	const FPreUpdateAndPollStats& GetPollStats() const { return PollStats; }

	/** Poll all the objects whose bit index is set in the array and copy any dirty data into ReplicationState buffers*/
	void PollAndCopyObjects(const FNetBitArrayView& ObjectsConsideredForPolling);

	/** Poll a single replicated object */
	void PollAndCopySingleObject(FInternalNetRefIndex ObjectIndex);

	/** Returns true if PollAndCopyObjects skips clean objects that are only polled when dirty. Push model validation needs to visit all objects. */
	static bool ShouldFilterOutNonDirtyPushBasedObjects();

private:

	/** Polls an object in every circumstance */
	void ForcePollObject(FInternalNetRefIndex ObjectIndex, FNetStatsContext* InNetStatsContext, FPreUpdateAndPollStats& InPollStats);

	/** Polls an object only if it is required or considered dirty. Push based state is validated if ValidationCollector is set. */
	void PushModelPollObject(FInternalNetRefIndex ObjectIndex, FNetStatsContext* InNetStatsContext, FPreUpdateAndPollStats& InPollStats, FPushModelValidationCollector* ValidationCollector);

private:

	UObjectReplicationBridge* ObjectReplicationBridge;
	FReplicationSystemInternal* ReplicationSystemInternal;

	FNetRefHandleManager& LocalNetRefHandleManager;
	FNetStatsContext* NetStatsContext = nullptr;
	const TNetChunkedArray<TObjectPtr<UObject>>& ReplicatedInstances;

	const FNetBitArrayView AccumulatedDirtyObjects;

	FNetBitArrayView DirtyObjectsToQuantize;
	FNetBitArrayView DirtyObjectsThisFrame;
	FNetBitArrayView GarbageCollectionAffectedObjects;

	FPreUpdateAndPollStats PollStats;

	bool bUsePerPropertyDirtyTracking = false;
	bool bValidatePushModel = false;
};

} // end namespace UE::Net::Private

