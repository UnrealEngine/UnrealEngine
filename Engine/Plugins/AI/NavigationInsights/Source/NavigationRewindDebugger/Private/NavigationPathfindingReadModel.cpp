// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationEventReadModel.h"

void FNavigationEventReadModel::ReadPathfindingQueriesForObject(uint64 ObjectId,
	TFunctionRef<void(const UE::Navigation::FPathfindingRecord&)> Callback) const
{
	const auto ReadOwner = [this, Callback](uint64 OwnerId)
	{
		if (const TArray<uint64>* const Ids = PathfindingQueriesByOwner.Find(OwnerId))
		{
			for (const uint64 Id : *Ids)
			{
				Callback(*PathfindingQueries.FindChecked(Id));
			}
		}
	};
	if (!ObjectId)
	{
		ReadOwner(0);
		return;
	}

	if (OwnerLookupMetadataRevision != PathfindingMetadataRevision
		|| OwnerLookupSessionGeneration != SessionGeneration
		|| OwnerLookupIdentityCount != PathfindingIdentities.Num())
	{
		PathfindingOwnersByObject.Reset();
		for (const TPair<uint64, UE::Navigation::FPathfindingIdentity>& Identity : PathfindingIdentities)
		{
			if (Identity.Value.ObjectId)
			{
				PathfindingOwnersByObject.FindOrAdd(Identity.Value.ObjectId).Add(Identity.Key);
			}
			if (Identity.Value.AliasObjectId && Identity.Value.AliasObjectId != Identity.Value.ObjectId)
			{
				PathfindingOwnersByObject.FindOrAdd(Identity.Value.AliasObjectId).Add(Identity.Key);
			}
		}
		OwnerLookupMetadataRevision = PathfindingMetadataRevision;
		OwnerLookupSessionGeneration = SessionGeneration;
		OwnerLookupIdentityCount = PathfindingIdentities.Num();
	}

	if (const TArray<uint64>* const OwnerIds = PathfindingOwnersByObject.Find(ObjectId))
	{
		for (const uint64 OwnerId : *OwnerIds)
		{
			ReadOwner(OwnerId);
		}
	}
}

