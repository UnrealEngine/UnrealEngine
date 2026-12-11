// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "StateStreamDefinitions.h"
#include "StateStreamTypeId.h"
#include "Templates/RefCounting.h"

#include <atomic>

namespace UE::StateStream
{

class IStateStreamDebugRenderer;

namespace Private
{
	struct FStateStreamLane;
}

/** One closed snapshot of a state stream, shared by its producer's chain and the consumer reading it. */
class FStateStreamTick : public UE::Private::FQueryableRefCountedObject
{
public:
	/** Time the producer closed this tick at, which interpolation targets */
	StateStreamTime TickTime = 0;

	/** Monotonic index of this tick within its stream */
	uint32 TickIndex = 0;

	/** Closed at a time earlier than the tick before it (the producer's clock went back): a consumer never blends across it, and
	 *  a time before it lands on it */
	bool bRewindsClock = false;
};

/** Producer side of one state stream: the tick boundaries its lane's producer drives. */
class IProducerProxy
{
public:
	/** Open the tick that writes land in */
	virtual void OpenCurrentTick() = 0;

	/** Close the current tick, stamped with Time. Returns it type-erased for publication (no RenderCore needed), or null if the stream publishes none. */
	virtual TRefCountPtr<FStateStreamTick> CloseCurrentTick(StateStreamTime Time) = 0;

	/** Free the ticks, entities and component data older than what the consumer still retains. Under the lane's consumer
	 *  lock, which a consumer proxy attaches under: a new proxy's first frame walks the chain these unlink. */
	virtual void ReclaimRetiredTicks() {}

	/** Whether the stream retains enough ticks to be checked at the close (see FStateStreamManager::CheckRetainedTicks). There
	 *  is no cap: a stalled consumer keeps them all. */
	virtual bool HoldsManyTicks() const
	{
		return false;
	}

	/** The closed ticks not reclaimed yet */
	virtual uint32 NumProducerTicks() const
	{
		return 0;
	}

	/** With no consumer proxy, the ticks are kept for a first consumer to read the stream from its first tick: retire every
	 *  one but the newest instead, a consumer coming later starts from a join tick. Under the lane's consumer lock, which
	 *  creating a proxy takes. */
	virtual void RetireUnconsumedTicks() {}

	/** Draw the producer's debug data. Any thread, so it must not read state only the producer may touch. */
	virtual void RenderDebugData(IStateStreamDebugRenderer& Renderer) {}

	/** Rebuild the debug data a draw asked for since the last refresh. Producer thread, after the tick closes, outside the
	 *  timings the stat draws. */
	virtual void RefreshDebugData() {}

	/** Leak backstop (see ~TStateStreamHandle): a still-valid handle died while its stream is alive */
	virtual void OnRemoveHandle(uint32 HandleId) {}

	virtual ~IProducerProxy() = default;
};

/** Consumer side of one state stream: interpolating and retiring the ticks it received. */
class IConsumerProxy
{
public:
	/** Adopt a tick returned by IProducerProxy::CloseCurrentTick as this stream's valid tick */
	virtual void SetPublishedTick(const TRefCountPtr<FStateStreamTick>& Tick) {}

	/** Interpolate at Time whatever this frame has not interpolated yet. Repeat calls within one frame must pass
	 *  the same Time. */
	virtual void InterpolateFrameData(StateStreamTime Time) = 0;

	/** Run the query systems registered on the stream */
	virtual void ExecuteRegisteredSystems() {}

	/** Release the ticks interpolation no longer needs. Ends the frame: the next InterpolateFrameData starts a new one. */
	virtual void GarbageCollectData() = 0;

	/** Index of the oldest tick this proxy still retains, published by GarbageCollectData. Any thread. Equal to the newest
	 *  published tick's index once a frame interpolated exactly at that tick and ended. */
	virtual uint32 GetConsumedTickIndex() const
	{
		return 0;
	}

	/** Publish the debug data the stat draws from the game thread. Consumer thread, after GarbageCollectData, outside the
	 *  timings the stat draws. */
	virtual void RefreshDebugData() {}

	virtual ~IConsumerProxy() = default;
};

/** A state stream bound to one lane. Owned by its manager, and kept in memory by its entity handles until
 *  the last one goes, so a handle outliving the manager never dangles. */
class IStateStream
{
public:
	/** Taken by every entity handle. A handle's pointer stays valid until it releases this. */
	void AddReference()
	{
		NumReferences.fetch_add(1, std::memory_order_relaxed);
	}

	/** Frees the stream when it drops the last reference */
	void ReleaseReference()
	{
		if (NumReferences.fetch_sub(1, std::memory_order_acq_rel) == 1)
		{
			delete this;
		}
	}

	/** Handle operations no-op from then on. Kept apart from ReleaseOwnership because the owner tears down
	 *  before every consumer lets go of the manager, and those consumers still read the stream. */
	void DisableHandleAccess()
	{
		bHandleAccessDisabled.store(true, std::memory_order_release);
	}

	/** Called once by the manager as it goes, disabling handle access if its owner has not already */
	void ReleaseOwnership()
	{
		DisableHandleAccess();
		ReleaseReference();
	}

	/** True once nothing may write to the stream anymore: handles only keep it in memory */
	bool IsHandleAccessDisabled() const
	{
		return bHandleAccessDisabled.load(std::memory_order_acquire);
	}

	/** True while a consumer reads the stream or holds a reservation on it: an entity created without one would never be read
	 *  nor freed (the stream outlives a consumer that let go of it). Any thread. */
	bool HasSubscriptions() const
	{
		return NumSubscriptions.load(std::memory_order_acquire) > 0;
	}

	/** Counts a consumer's subscription or reservation, as it starts (see HasSubscriptions). The manager's, under the lane's consumer lock. */
	void AddSubscription()
	{
		NumSubscriptions.fetch_add(1, std::memory_order_release);
	}

	/** Counts a subscription out, once it holds neither a consumer nor a reservation. The manager's, under the lane's consumer lock. */
	void RemoveSubscription()
	{
		NumSubscriptions.fetch_sub(1, std::memory_order_release);
	}

	/** Get the state stream id */
	virtual uint32 GetStreamId() = 0;

	/** Get the state stream debug name */
	virtual const TCHAR* GetDebugName() const
	{
		return TEXT("Unknown");
	}

	/** Producer-side proxy, driven by the lane's producer */
	virtual IProducerProxy& GetProducerProxy() = 0;

	/** Consumer-side proxy of a consumer type, driven by the consumer of that type. Created by the first call,
	 *  which may come from any thread; from then on it holds back the producer's reclaim until it collects. */
	virtual IConsumerProxy& GetConsumerProxy(uint32 ConsumerTypeId) = 0;

	/** Consumer type whose proxy retains the oldest tick, or INDEX_NONE when no proxy exists */
	virtual int32 GetSlowestConsumerTypeId() const = 0;

	/** A consumer claims the stream: its type's proxy made, or brought back from a drop (see DropConsumerProxy). Under the
	 *  lane's consumer lock. */
	virtual void AttachConsumerProxy(uint32 ConsumerTypeId)
	{
		GetConsumerProxy(ConsumerTypeId);
	}

	/** The proxy of a consumer type that has no consumer anymore stops holding back the producer's ticks, which reached their
	 *  cap: it lets go of everything it holds, and a consumer claiming it later starts from a join tick. Under the lane's
	 *  consumer lock, no consumer of the type subscribed. */
	virtual void DropConsumerProxy(uint32 ConsumerTypeId) {}

	/** Lane this stream is bound to, set once at registration by the manager owning InLane */
	void SetLaneId(uint32 InLaneId, Private::FStateStreamLane& InLane)
	{
		BoundLaneId = InLaneId;
		BoundLane = &InLane;
		ProducerThreadValidator = UE::StateStream::Private::GetProducerThreadValidator(InLaneId);
	}

	/** Get the lane id */
	uint32 GetLaneId() const
	{
		return BoundLaneId;
	}

	/** The lane this stream is bound to, null before registration. Owned by the manager: valid while handle access is on */
	Private::FStateStreamLane* GetBoundLane() const
	{
		return BoundLane;
	}

	/** True on a thread the bound lane names its producer thread, which writes without a write scope */
	bool IsProducerThread() const
	{
		return ProducerThreadValidator && ProducerThreadValidator();
	}

protected:
	/** Only ReleaseReference deletes a stream */
	virtual ~IStateStream() = default;

	// Not named LaneId, so implementers can take a LaneId parameter without shadowing it (C4458).
	uint32 BoundLaneId = 0;

	/** See GetBoundLane */
	Private::FStateStreamLane* BoundLane = nullptr;

	/** Threads the bound lane allows to write this stream, or null to allow only the tick's opening thread */
	UE::StateStream::FThreadValidator ProducerThreadValidator = nullptr;

private:
	/** The owner's reference plus one per entity handle */
	std::atomic<int32> NumReferences = 1;

	std::atomic<bool> bHandleAccessDisabled = false;

	/** The lane's subscriptions to this stream, each holding a consumer or a reservation (see HasSubscriptions) */
	std::atomic<int32> NumSubscriptions = 0;
};

}
