// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/TransactionallySafeMutex.h"
#include "Containers/Map.h"

struct FMassArchetypeData;

namespace UE::Mass::Private
{
	/**
	 * Drained archetypes that still hold slack, in the order they drained, with the slack each holds. Releasing the slack of
	 * the oldest ones until the total fits a byte budget is the only eviction.
	 * Every public function keeps the list itself consistent across threads. ReclaimOldestWhileOver also frees the evicted
	 * archetypes' storage, so it must not run while entities may be added to them, which limits it to the synchronous API.
	 */
	class FDrainedArchetypeList
	{
	public:
		/**
		 * Appends an archetype that holds no entities as the most recently drained entry. The archetype must not be on the list
		 * already, and one that is raises an ensure and stays where it is.
		 */
		void Add(FMassArchetypeData& Archetype, int64 SlackBytes);

		/** Takes an archetype off the list without releasing its slack. Does nothing for an archetype that is not on it. */
		void Remove(const FMassArchetypeData& Archetype);

		bool Contains(const FMassArchetypeData& Archetype) const;

		/** Releases the slack of the least recently drained archetypes until the combined slack fits BudgetBytes. */
		void ReclaimOldestWhileOver(int64 BudgetBytes);

		/** @return the combined slack, in bytes, of the archetypes currently on the list. */
		int64 GetRetainedBytes() const;

	private:
		/**
		 * One link of the drain-ordered list threaded through Nodes. Links are keys rather than node pointers since the map
		 * can relocate its entries when it grows.
		 */
		struct FNode
		{
			FMassArchetypeData* Previous = nullptr;
			FMassArchetypeData* Next = nullptr;
			int64 SlackBytes = 0;
		};

		/** Remove for callers that already hold Mutex. */
		void RemoveLocked(const FMassArchetypeData& Archetype);

		/** Joins the neighbors of a node that has already been removed from Nodes. */
		void Unlink(const FNode& Node);

		/**
		 * Holds exactly the archetypes on the list, so it never outgrows the number of archetypes that are empty at once. The raw
		 * pointers stay valid because a manager never destroys its archetypes, so removing one has to take it off this list first.
		 */
		TMap<const FMassArchetypeData*, FNode> Nodes;
		FMassArchetypeData* Oldest = nullptr;
		FMassArchetypeData* Newest = nullptr;
		int64 RetainedBytes = 0;

		/** Processors creating entities of different archetypes run in parallel, and each refill takes its archetype off the list. */
		mutable UE::FTransactionallySafeMutex Mutex;
	};
} // namespace UE::Mass::Private
