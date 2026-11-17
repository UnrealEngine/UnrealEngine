// Copyright Epic Games, Inc. All Rights Reserved.

#include "Entity/EntityTickUpdates.h"

namespace UE::StateStream::Private
{
	void FProducerTickUpdates::ResetForReuse()
	{
		// A component the tick listed no page of is not kept for the next use: one gone quiet or emptied holds nothing in the pool
		bool bKeepsComponents = false;
		for (TUniquePtr<FTickBaseState>& ComponentValues : TickComponents)
		{
			if (ComponentValues && ComponentValues->IsEmpty())
			{
				ComponentValues.Reset();
			}
			else if (ComponentValues)
			{
				ComponentValues->ResetForReuse();
				bKeepsComponents = true;
			}
		}
		if (!bKeepsComponents)
		{
			TickComponents.Empty();
		}
		CreatedEntities.ResetKeepingCapacity();
		DeletedEntities.ResetKeepingCapacity();
		TaggedEntities.ResetKeepingCapacity();
		JoinEntities.Reset();
		bIsJoinTick = false;
	}

	bool FProducerTickUpdates::HasReusedMemory() const
	{
		return !TickComponents.IsEmpty() || CreatedEntities.GetCapacity() > 0 || DeletedEntities.GetCapacity() > 0 || TaggedEntities.GetCapacity() > 0;
	}

	uint64 FProducerTickUpdates::GetAllocatedSize() const
	{
		uint64 AllocatedSize = TickComponents.GetAllocatedSize() + GetEntitySize();
		for (const TUniquePtr<FTickBaseState>& ComponentValues : TickComponents)
		{
			if (ComponentValues)
			{
				AllocatedSize += ComponentValues->GetAllocatedSize();
			}
		}
		return AllocatedSize;
	}

	uint64 FProducerTickUpdates::GetEntitySize() const
	{
		return CreatedEntities.GetAllocatedSize() + DeletedEntities.GetAllocatedSize() + TaggedEntities.GetAllocatedSize() + (JoinEntities ? sizeof(FChunkedBitArray) + JoinEntities->GetAllocatedSize() : 0);
	}
}
