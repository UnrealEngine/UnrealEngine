// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "ExecutionManager.h"
#include "Mass/EntityHandle.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Misc/NotNull.h"
#include "UObject/WeakObjectPtrTemplates.h"

struct FMassEntityManager;
struct FMassEntityQuery;
struct FMassExecutionContext;

namespace verse
{
	class entity;
	class transform_component;
}

/**
 * Per-world queue of pending SceneGraph -> Mass transform publications, owned by USceneGraphMassSubsystem.
 * The publication logic lives in EntityMassHelper.cpp; the owner only carries the storage and calls Release() from its Deinitialize.
 * Game thread only (transform setters are game-thread bound), so no lock is needed.
 * Non-copyable: a copy would duplicate the registered publication node handle, and both copies would unregister it.
 */
struct FSceneGraphMassTransformQueue
{
	FSceneGraphMassTransformQueue() = default;
	FSceneGraphMassTransformQueue(const FSceneGraphMassTransformQueue&) = delete;
	FSceneGraphMassTransformQueue& operator=(const FSceneGraphMassTransformQueue&) = delete;

	/** Calls Release(), covering destruction paths that skip the owner's explicit call. */
	~FSceneGraphMassTransformQueue();

	/** One queued entity: a transform publication queued by MarkTransformDirty, or a render offset evaluation queued by MarkRenderOffsetDirty. */
	struct FEntry
	{
		/** Owning SceneGraph entity; weak so a destruction (and object-slot reuse) before the flush is detected. */
		TWeakObjectPtr<const verse::entity> Entity;

		/**
		 * Mass entity handle at mark time; the flush skips entries whose handle no longer matches the live state
		 * (a destroyed incarnation - the re-created one queues its own entry).
		 * A render offset entry marked before the entity had a handle holds none, and is taken whatever handle the state holds at the flush.
		 */
		FMassEntityHandle EntityHandle;
	};

	/** Entities to publish on the next flush, in mark order (later marks overwrite via FEntityMassState::PendingTransform). */
	TArray<FEntry> Entries;

	/** Handles receiving the batched TransformChanged signal; moved out at each publishing flush. */
	TArray<FMassEntityHandle> EntitiesToSignal;

	/**
	 * Whether a render offset is queued or carried.
	 * One is queued from a MarkRenderOffsetDirty on an entity that carries none to the end of the FlushRenderOffsets that evaluates it.
	 * One is carried while an entity is presented away from where it is simulated.
	 */
	bool HasRenderOffsetWork() const
	{
		return !RenderOffsetEntries.IsEmpty() || !RenderOffsetEntriesInFlush.IsEmpty() || NumCarriedRenderOffsets > 0;
	}

	/** Queues an entity that carries no render offset for the next FlushRenderOffsets to ask about. */
	void QueueRenderOffset(const FEntry& Entry)
	{
		RenderOffsetEntries.Add(Entry);
		SyncRenderOffsetWorkCount();
	}

	/** Counts an entity built with a render offset since the last FlushRenderOffsets. */
	void AddCarriedRenderOffset()
	{
		++NumCarriedRenderOffsets;
		SyncRenderOffsetWorkCount();
	}

	/** Keeps the carried count above zero for a marked entity that carries a render offset: it stands for the entry the entity is not given. */
	void KeepRenderOffsetCarried()
	{
		NumCarriedRenderOffsets = FMath::Max(NumCarriedRenderOffsets, 1);
		SyncRenderOffsetWorkCount();
	}

	/** The entries queued for the next FlushRenderOffsets. */
	TConstArrayView<FEntry> GetQueuedRenderOffsets() const
	{
		return RenderOffsetEntries;
	}

	/** Drops every queued entry and the carried count. */
	void ResetRenderOffsets()
	{
		RenderOffsetEntries.Reset();
		RenderOffsetEntriesInFlush.Reset();
		NumCarriedRenderOffsets = 0;
		SyncRenderOffsetWorkCount();
	}

	/**
	 * The entries one FlushRenderOffsets consumes.
	 * They are taken out of the queue on construction, since an evaluation can queue more entities, and still count as work until Finish.
	 */
	class FRenderOffsetFlush
	{
	public:
		explicit FRenderOffsetFlush(FSceneGraphMassTransformQueue& InQueue)
			: Queue(InQueue)
		{
			Swap(Queue.RenderOffsetEntries, Queue.RenderOffsetEntriesInFlush);
		}

		~FRenderOffsetFlush()
		{
			checkf(bFinished, TEXT("A render offset flush ends with Finish, which gives the queue its carried count"));
		}

		FRenderOffsetFlush(const FRenderOffsetFlush&) = delete;
		FRenderOffsetFlush& operator=(const FRenderOffsetFlush&) = delete;

		TConstArrayView<FEntry> GetEntries() const
		{
			return Queue.RenderOffsetEntriesInFlush;
		}

		/** Drops the consumed entries and records how many Mass entities carry a render offset once the flush lands. */
		void Finish(const int32 NumCarried)
		{
			Queue.RenderOffsetEntriesInFlush.Reset();
			Queue.NumCarriedRenderOffsets = NumCarried;
			Queue.SyncRenderOffsetWorkCount();
			bFinished = true;
		}

	private:
		FSceneGraphMassTransformQueue& Queue;
		bool bFinished = false;
	};

	/**
	 * Publication node in the world's PrePhysics execution phase, registered by USceneGraphMassSubsystem::Initialize.
	 * Unconditional rather than signaled: it exits on an empty queue, and a mark needs no Signal to bring it.
	 * A mark that lands after the node ran is published by the end-of-frame processor.
	 */
	FUpdateConnector PublicationNode;

	/**
	 * Releases pending entries (clearing the per-entity dirty flags they hold) and unregisters the publication node.
	 * Unregisters at the execution manager, so it works even after the owning phase was destroyed.
	 * Defined in EntityMassHelper.cpp, next to the publication logic and the dirty flags' state store.
	 */
	void Release();

private:
	/** Entities that carry no render offset and that the next FlushRenderOffsets asks about, queued by MarkRenderOffsetDirty. */
	TArray<FEntry> RenderOffsetEntries;

	/** The entries a FlushRenderOffsets is consuming, kept for its allocation: an evaluation can queue more entities. */
	TArray<FEntry> RenderOffsetEntriesInFlush;

	/**
	 * How many Mass entities carried FMassRenderOffsetFragment at the end of the last FlushRenderOffsets, plus those built with one since.
	 * One destroyed since stays counted until the next flush, which a count above zero is enough to bring.
	 * A MarkRenderOffsetDirty on an entity that carries one keeps it above zero.
	 */
	int32 NumCarriedRenderOffsets = 0;

	/** Whether this queue is counted in UE::SceneGraphAPI::Mass::GNumQueuesWithRenderOffsetWork. */
	bool bCountedRenderOffsetWork = false;

	/**
	 * Brings GNumQueuesWithRenderOffsetWork in step with HasRenderOffsetWork.
	 * Every function that changes one of the three members above ends with it, and nothing else can change them.
	 */
	void SyncRenderOffsetWorkCount();
};

namespace UE::SceneGraphAPI::Mass
{
	/**
	 * How many transform queues, over every world, have a render offset queued or carried.
	 * Game thread only.
	 */
	extern int32 GNumQueuesWithRenderOffsetWork;

	/**
	 * Whether any world has a render offset queued or carried.
	 * The test a transform that moved makes before MarkRenderOffsetDirtyIfOriginParentHasOffset, which looks up its world and its queue.
	 */
	inline bool HasAnyRenderOffsetWork()
	{
		return GNumQueuesWithRenderOffsetWork > 0;
	}

	/**
	 * Queues the entity for the next FlushRenderOffsets.
	 * An entity that carries an offset is asked on every pass, and is not queued.
	 * For anything that may have changed how far from where it is simulated the entity is presented.
	 * A world with no replicated movement handler ignores the call.
	 * Game thread only.
	 */
	void MarkRenderOffsetDirty(TNotNull<const verse::entity*> Entity);

	/**
	 * MarkRenderOffsetDirty for an entity that moved, or that was reevaluated with no signal behind it.
	 * Neither changes an offset of its own, which its own render signal marks.
	 * Where it is presented can still have changed when its parent or origin is presented away.
	 * So the entity is queued only while its parent or origin has a render offset queued or carried.
	 * The call is ignored the rest of the time.
	 * OriginParentTransform is the transform of that parent or origin, as the reevaluation of the entity's transform resolved it.
	 * It is null when the entity follows none.
	 * Game thread only.
	 */
	void MarkRenderOffsetDirtyIfOriginParentHasOffset(TNotNull<const verse::entity*> Entity, const verse::transform_component* OriginParentTransform);

	/**
	 * Publishes how far from where it is simulated the world's replicated movement handler presents its entities, as FMassRenderOffsetFragment.
	 * CarriedQuery lists the Mass entities that carry the fragment, with FVerseEntityFragment read and FMassRenderOffsetFragment written.
	 * Each is asked again on every pass, so a change or an end of its offset reaches Mass even when the handler raised no signal.
	 * Its fragment is rewritten in place.
	 * An entity queued by MarkRenderOffsetDirty that carries none is asked once.
	 * Fragments to add and to remove, and RenderTransformChanged for every entity whose offset changed, go through one deferred command.
	 * USceneGraphTransformPublicationProcessor calls it once per Mass end-of-frame pass, ahead of FlushDirtyTransforms.
	 * Game thread only.
	 *
	 * When the render offset of an entity is evaluated:
	 * - Its transform raises the render signal: MarkRenderOffsetDirty.
	 * - A reevaluation of its transform consumes a signal that moved nothing, as the render signal of its parent or origin: MarkRenderOffsetDirty.
	 * - Any other reevaluation of its transform: MarkRenderOffsetDirtyIfOriginParentHasOffset.
	 * - It carries the fragment: it is asked on every pass, and needs no mark.
	 * - Its Mass entity is built: the offset is staged in the composition the entity is built from.
	 * An entity that carries no fragment is never asked on its own.
	 * So a handler that starts presenting one away raises the render signal of its transform, or of the transform it follows.
	 */
	void FlushRenderOffsets(FMassEntityManager& EntityManager, FMassExecutionContext& Context, FMassEntityQuery& CarriedQuery);
} // namespace UE::SceneGraphAPI::Mass
