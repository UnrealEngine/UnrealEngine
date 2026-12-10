// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DrainedArchetypeList.h"
#include "Async/UniqueLock.h"
#include "MassArchetypeData.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::Mass::Private
{
	void FDrainedArchetypeList::Add(FMassArchetypeData& Archetype, int64 SlackBytes)
	{
		UE::TUniqueLock Lock(Mutex);

		if (ensureMsgf(!Nodes.Contains(&Archetype), TEXT("Adding an archetype that is already on the drained list")))
		{
			Nodes.Add(&Archetype, FNode{ Newest, nullptr, SlackBytes });
			if (Newest)
			{
				Nodes.FindChecked(Newest).Next = &Archetype;
			}
			else
			{
				Oldest = &Archetype;
			}
			Newest = &Archetype;

			RetainedBytes += SlackBytes;
		}
	}

	void FDrainedArchetypeList::Remove(const FMassArchetypeData& Archetype)
	{
		UE::TUniqueLock Lock(Mutex);
		RemoveLocked(Archetype);
	}

	bool FDrainedArchetypeList::Contains(const FMassArchetypeData& Archetype) const
	{
		UE::TUniqueLock Lock(Mutex);
		return Nodes.Contains(&Archetype);
	}

	void FDrainedArchetypeList::ReclaimOldestWhileOver(int64 BudgetBytes)
	{
		UE::TUniqueLock Lock(Mutex);

		TRACE_CPUPROFILER_EVENT_SCOPE_CONDITIONAL(FDrainedArchetypeList::ReclaimOldestWhileOver, Oldest && RetainedBytes > BudgetBytes);

		while (Oldest && RetainedBytes > BudgetBytes)
		{
			FMassArchetypeData* Evicted = Oldest;
			RemoveLocked(*Evicted);
			Evicted->ReclaimDrainedSlack();
		}
	}

	int64 FDrainedArchetypeList::GetRetainedBytes() const
	{
		UE::TUniqueLock Lock(Mutex);
		return RetainedBytes;
	}

	void FDrainedArchetypeList::RemoveLocked(const FMassArchetypeData& Archetype)
	{
		check(Mutex.IsLocked());

		FNode Node;
		if (Nodes.RemoveAndCopyValue(&Archetype, Node))
		{
			Unlink(Node);
		}
	}

	void FDrainedArchetypeList::Unlink(const FNode& Node)
	{
		if (Node.Previous)
		{
			Nodes.FindChecked(Node.Previous).Next = Node.Next;
		}
		else
		{
			Oldest = Node.Next;
		}

		if (Node.Next)
		{
			Nodes.FindChecked(Node.Next).Previous = Node.Previous;
		}
		else
		{
			Newest = Node.Previous;
		}

		RetainedBytes -= Node.SlackBytes;
	}
} // namespace UE::Mass::Private
