// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

	void NotifyNavigationPathfindingConnectionForTests()
	{
		InvalidateRecordingEpoch(false);
	}

	bool GetPathfindingLastQueryClock(double& OutTime, uint64& OutWorldId)
	{
		FScopeLock Lock(&PathfindingLock);
		if (!PathfindingState || !PathfindingState->RecordedQueries)
		{
			return false;
		}
		OutTime = PathfindingState->LastQueryTime;
		OutWorldId = PathfindingState->LastQueryWorldId;
		return true;
	}

	uint64 GetPathfindingRecordedPaths()
	{
		FScopeLock Lock(&PathfindingLock);
		return PathfindingState ? PathfindingState->Paths.Num() : 0;
	}

	bool GetPathfindingLastRecord(FPathfindingRecord& OutRecord)
	{
		FScopeLock Lock(&PathfindingLock);
		if (!PathfindingState || !PathfindingState->LastRecord.IsSet())
		{
			return false;
		}

		OutRecord = PathfindingState->LastRecord.GetValue();

		return true;
	}

	bool GetPathfindingLastInvalidation(FPathfindingInvalidation& OutInvalidation)
	{
		FScopeLock Lock(&PathfindingLock);
		if (!PathfindingState || !PathfindingState->LastInvalidation.IsSet())
		{
			return false;
		}

		OutInvalidation = PathfindingState->LastInvalidation.GetValue();

		return true;
	}

	uint64 GetPathfindingRecordedQueries()
	{
		FScopeLock Lock(&PathfindingLock);
		return PathfindingState ? PathfindingState->RecordedQueries : 0;
	}

	uint64 GetPathfindingFilterCount()
	{
		FScopeLock Lock(&PathfindingLock);
		return PathfindingState ? PathfindingState->FilterCount : 0;
	}


	bool HasPathfindingCollectionState()
	{
		FScopeLock Lock(&PathfindingLock);
		return PathfindingState.IsValid();
	}

	uint64 GetPathfindingCollectionAllocations()
	{
		FScopeLock Lock(&PathfindingLock);
		return CollectionAllocations;
	}

	uint64 GetPathfindingTotalQueryEvents()
	{
		FScopeLock Lock(&PathfindingLock);
		return TotalQueryEvents;
	}

	void CopyPathfindingRecordedIdentities(TArray<FPathfindingIdentity>& OutIdentities)
	{
		OutIdentities.Reset();
		FScopeLock Lock(&PathfindingLock);
		if (!PathfindingState)
		{
			return;
		}

		for (const TPair<TWeakObjectPtr<const UObject>, FIdentityEntry>& Identity : PathfindingState->Identities)
		{
			if (Identity.Value.bPublished)
			{
				OutIdentities.Add(Identity.Value.Snapshot);
			}
			if (Identity.Value.bWorkerOwnerPublished)
			{
				OutIdentities.Add(Identity.Value.WorkerOwnerSnapshot);
			}
		}
	}
