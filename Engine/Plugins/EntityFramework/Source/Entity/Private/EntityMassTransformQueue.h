// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "ExecutionManager.h"
#include "Mass/EntityHandle.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace verse
{
	class entity;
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

	/** One pending transform publication, queued by MarkTransformDirty and consumed by the publication node. */
	struct FEntry
	{
		/** Owning SceneGraph entity; weak so a destruction (and object-slot reuse) before the flush is detected. */
		TWeakObjectPtr<const verse::entity> Entity;

		/**
		 * Mass entity handle at mark time; the flush skips entries whose handle no longer matches the live state
		 * (a destroyed incarnation - the re-created one queues its own entry).
		 */
		FMassEntityHandle EntityHandle;
	};

	/** Entities to publish on the next flush, in mark order (later marks overwrite via FEntityMassState::PendingTransform). */
	TArray<FEntry> Entries;

	/** Handles receiving the batched TransformChanged signal; moved out at each publishing flush. */
	TArray<FMassEntityHandle> EntitiesToSignal;

	/**
	 * Publication node in the world's PrePhysics execution phase, registered by USceneGraphMassSubsystem::Initialize.
	 * Unconditional (early-outs on an empty queue) rather than signaled:
	 * propagation marks land after the phase walk passed this node and the executor wipes pending signals at graph completion, so a signaled node starves.
	 */
	FUpdateConnector PublicationNode;

	/**
	 * Releases pending entries (clearing the per-entity dirty flags they hold) and unregisters the publication node.
	 * Unregisters at the execution manager, so it works even after the owning phase was destroyed.
	 * Defined in EntityMassHelper.cpp, next to the publication logic and the dirty flags' state store.
	 */
	void Release();
};
