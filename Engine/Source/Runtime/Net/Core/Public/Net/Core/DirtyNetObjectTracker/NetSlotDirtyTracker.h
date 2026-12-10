// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "HAL/PlatformMath.h"
#include "Templates/TypeHash.h"
#include <atomic>

class FNetCoreModule;

namespace UE::Net::Private
{
	class FNetSlotDirtyTrackerImpl;
}

namespace UE::Net
{

/** Identifies an FNetSlotDirtyTracker slot by its index and the generation it had when the id was handed out. */
class FNetSlotId
{
public:
	/** The value of any id handed out by the tracker fits in this many bits. */
	static constexpr uint32 MaxValueBits = 62U;
	static constexpr uint32 IndexBits = 22U;
	/** The bits between the index and the generation are zero in ids handed out by the tracker, which leaves them to users such as push ids. */
	static constexpr uint32 GenerationShift = 38U;
	static constexpr uint32 GenerationBits = MaxValueBits - GenerationShift;

	/** Constructs an invalid id. */
	FNetSlotId() = default;

	/** Rebuilds an id from GetValue. */
	explicit FNetSlotId(uint64 InValue)
	: Value(InValue)
	{
	}

	/** Rebuilds an id from the GetIndex and GetGeneration of an id the tracker handed out, for subscribers that store them separately. */
	FNetSlotId(uint32 SlotIndex, uint32 Generation)
	: Value((uint64(Generation) << GenerationShift) | uint64(SlotIndex))
	{
	}

	/** The invalid id has the same value as an invalid push model id. */
	uint64 GetValue() const
	{
		return Value;
	}

	uint32 GetIndex() const
	{
		return static_cast<uint32>(Value & ((1ULL << IndexBits) - 1U));
	}

	uint32 GetGeneration() const
	{
		return static_cast<uint32>(Value >> GenerationShift);
	}

	/** True for any id handed out by the tracker, even after its slot is released. FNetSlotDirtyTracker::IsLiveSlot tells whether the slot still exists. */
	bool IsValid() const
	{
		return Value != InvalidValue;
	}

	bool operator==(FNetSlotId Other) const
	{
		return Value == Other.Value;
	}

	bool operator!=(FNetSlotId Other) const
	{
		return Value != Other.Value;
	}

	friend uint32 GetTypeHash(FNetSlotId SlotId)
	{
		return ::GetTypeHash(SlotId.Value);
	}

private:
	static constexpr uint64 InvalidValue = ~0ULL;

	uint64 Value = InvalidValue;
};

/** Dirty slots handed to a subscriber, with only the non-zero mask words of each slot stored. */
class FNetSlotDirtyBatch
{
public:
	struct FEntry
	{
		FNetSlotId SlotId;
		/** Bit N is set when mask word MaskWordBase + N of the slot is stored. */
		uint64 WordMask = 0;
		/** Index in the batch word array of the first stored word. */
		uint32 FirstWordIndex = 0;
		/** Non-zero only for slots of more than 64 words, which get an entry per 64 words. */
		uint32 MaskWordBase = 0;
	};

	TConstArrayView<FEntry> GetEntries() const
	{
		return Entries;
	}

	bool IsEmpty() const
	{
		return Entries.IsEmpty();
	}

	/** Calls Functor(uint32 Bit) for each dirty bit of an entry, in increasing order. */
	template<typename FunctorType>
	void ForAllSetBits(const FEntry& Entry, FunctorType&& Functor) const;

private:
	friend Private::FNetSlotDirtyTrackerImpl;

	uint32 GetByteCount() const
	{
		return static_cast<uint32>(Entries.Num() * sizeof(FEntry) + Words.Num() * sizeof(uint64));
	}

	void Reset();
	void Append(const FNetSlotDirtyBatch& Other);

	TArray<FEntry> Entries;
	TArray<uint64> Words;
};

/** Receives the dirty bits of the slots it subscribes to. */
class INetSlotDirtySubscriber
{
public:
	virtual ~INetSlotDirtySubscriber() = default;

	/**
	 * Called by FNetSlotDirtyTracker::Collect with everything marked since the subscriber's last collect.
	 * Also called during another subscriber's collect when this subscriber's inbox is full and it is not between Collect and EndCollect.
	 * Entries can be delivered more than once if a collect is repeated in a transaction, so applying them must be idempotent.
	 * Must not call back into the tracker.
	 */
	virtual void ApplyDirtySlots(const FNetSlotDirtyBatch& Batch) = 0;
};

/**
 * Tracks dirty bits for objects that opted in, shared by up to MaxSubscriberCount subscribers that collect independently.
 * Each object owns a slot identified by an FNetSlotId, and a mask of up to MaxBitCount bits.
 * Marking is lock free and can be done from any thread. Collect, subscribe and unsubscribe are serialized by a mutex.
 * A mark is delivered by the first collect that starts once both it and any concurrent mark of a nearby slot have returned.
 */
class FNetSlotDirtyTracker
{
public:
	using FSubscriberId = uint32;

	static constexpr FSubscriberId InvalidSubscriberId = ~0U;
	static constexpr uint32 MaxSubscriberCount = 1024U;
	static constexpr uint32 MaxBitCount = 1U << 16U;

	/**
	 * Whether push model marks of Iris objects go through slots, controlled by net.Iris.UseSlotDirtyTracker.
	 * The value is read when the first user is added and stays fixed while any user exists.
	 */
	static bool IsEnabled()
	{
		return GetMarkState().IsEnabled();
	}

	/** IsEnabled and whether the marked state is read-only, read with one load by callers that check both on every mark. */
	class FMarkState
	{
	public:
		bool IsEnabled() const
		{
			return (Value & EnabledFlag) != 0U;
		}

		/** See SetReadOnly. */
		bool IsReadOnly() const
		{
			return (Value & ReadOnlyFlag) != 0U;
		}

	private:
		friend FNetSlotDirtyTracker;

		explicit FMarkState(uint32 InValue)
		: Value(InValue)
		{
		}

		uint32 Value;
	};

	static FMarkState GetMarkState()
	{
		return FMarkState(State.load(std::memory_order_relaxed));
	}

	/**
	 * Sets whether the state that marks describe is being read, such as while a replication system polls and sends, so that it must not change.
	 * Callers of the marks report marks made meanwhile, which are still delivered by the next collect. FGlobalDirtyNetObjectTracker keeps it in step with the lock of its dirty list.
	 */
	NETCORE_API static void SetReadOnly(bool bReadOnly);

	/**
	 * Whether Iris objects whose push based state has several owners rely on push model marks instead of polling all their state,
	 * controlled by net.Iris.SlotDirtyTracker.UseMultiOwnerPushModel. Only true while IsEnabled, and fixed the same way.
	 */
	static bool IsMultiOwnerPushModelEnabled()
	{
		return bIsMultiOwnerPushModelEnabled.load(std::memory_order_relaxed);
	}

	/** Adds a user that relies on IsEnabled not changing, such as a replication system, whether or not it subscribes. */
	AUTORTFM_OPEN NETCORE_API static void AddUser();

	/** Removes a user added with AddUser. */
	AUTORTFM_OPEN NETCORE_API static void RemoveUser();

	/** Marks Bit of the slot dirty. Bits outside the slot's mask and stale ids are ignored. */
	AUTORTFM_OPEN NETCORE_API static void MarkDirty(FNetSlotId SlotId, uint32 Bit);

	/** Marks the bits from FirstBit to LastBit inclusive dirty. Bits outside the slot's mask are ignored. */
	AUTORTFM_OPEN NETCORE_API static void MarkDirtyRange(FNetSlotId SlotId, uint32 FirstBit, uint32 LastBit);

	/** Returns InvalidSubscriberId if MaxSubscriberCount subscribers are already registered. The subscriber must outlive its registration. */
	AUTORTFM_OPEN NETCORE_API static FSubscriberId RegisterSubscriber(INetSlotDirtySubscriber* Subscriber);

	/** Unsubscribes from all slots, releasing those without subscribers, and drops undelivered entries. Must not overlap a Collect of the subscriber. */
	AUTORTFM_OPEN NETCORE_API static void UnregisterSubscriber(FSubscriberId SubscriberId);

	/**
	 * Subscribes to the slot ExistingSlotId if it is live, or else to a new slot with BitCount bits rounded up to whole 64-bit words.
	 * Returns the id of the subscribed slot, or an invalid id if no slot could be allocated.
	 */
	NETCORE_API static FNetSlotId Subscribe(FSubscriberId SubscriberId, FNetSlotId ExistingSlotId, uint32 BitCount);

	/**
	 * Unsubscribes from the slot and releases it if no subscriber is left, after which the id is no longer live.
	 * Returns true if the slot is released. Inside a transaction both happen when it commits, and the subscriber keeps receiving the slot's marks until then.
	 */
	NETCORE_API static bool Unsubscribe(FSubscriberId SubscriberId, FNetSlotId SlotId);

	/**
	 * Gathers all dirty slots into the inboxes of their subscribers, then calls ApplyDirtySlots on this subscriber with its inbox.
	 * The subscriber is considered busy until EndCollect, during which other collects never apply entries to it.
	 * Calls for one subscriber must not overlap each other or its UnregisterSubscriber.
	 */
	NETCORE_API static void Collect(FSubscriberId SubscriberId);

	/** Ends the busy period started by Collect. Inside a transaction it ends when the transaction completes. */
	NETCORE_API static void EndCollect(FSubscriberId SubscriberId);

	/** Returns true if the slot id refers to a live slot. */
	AUTORTFM_OPEN NETCORE_API static bool IsLiveSlot(FNetSlotId SlotId);

protected:
	friend FNetCoreModule;

	static void Init();
	static void Deinit();

private:
	friend Private::FNetSlotDirtyTrackerImpl;

	static void SetEnabled(bool bEnabled);

	static constexpr uint32 EnabledFlag = 1U;
	static constexpr uint32 ReadOnlyFlag = 2U;

	static Private::FNetSlotDirtyTrackerImpl* Instance;
	static NETCORE_API std::atomic<uint32> State;
	static NETCORE_API std::atomic<bool> bIsMultiOwnerPushModelEnabled;
};

/**
 * Push ids of objects whose push model marks go through slots. A slot holds the RepIndices of all owners of one replicated object back to back,
 * and an owner's push id is the slot id plus the slot bit of the owner's RepIndex 0.
 */
namespace PushModelDirtySlot
{
	inline constexpr uint32 FirstBitShift = FNetSlotId::IndexBits;
	inline constexpr uint32 FirstBitBits = FNetSlotId::GenerationShift - FNetSlotId::IndexBits;
	inline constexpr uint64 FirstBitMask = ((1ULL << FirstBitBits) - 1U) << FirstBitShift;

	static_assert(FNetSlotDirtyTracker::MaxBitCount <= (1U << FirstBitBits), "Push ids must hold the first bit of any owner.");

	inline uint64 MakePushId(FNetSlotId SlotId, uint32 FirstBit)
	{
		return SlotId.GetValue() | (uint64(FirstBit) << FirstBitShift);
	}

	/** Returns the invalid slot id for the invalid push id. */
	inline FNetSlotId GetSlotId(uint64 PushId)
	{
		return PushId == FNetSlotId().GetValue() ? FNetSlotId() : FNetSlotId(PushId & ~FirstBitMask);
	}

	inline uint32 GetFirstBit(uint64 PushId)
	{
		return static_cast<uint32>((PushId & FirstBitMask) >> FirstBitShift);
	}

	/** Marks the slot bit of the owner's RepIndex dirty. Stale and invalid push ids are ignored. */
	AUTORTFM_OPEN NETCORE_API void MarkDirty(uint64 PushId, uint32 RepIndex);

	/** Marks the slot bits of the owner's RepIndices from FirstRepIndex to LastRepIndex inclusive dirty. Stale and invalid push ids are ignored. */
	AUTORTFM_OPEN NETCORE_API void MarkDirtyRange(uint64 PushId, uint32 FirstRepIndex, uint32 LastRepIndex);
}

template<typename FunctorType>
void FNetSlotDirtyBatch::ForAllSetBits(const FEntry& Entry, FunctorType&& Functor) const
{
	uint32 WordIndex = Entry.FirstWordIndex;
	for (uint64 WordMask = Entry.WordMask; WordMask != 0; WordMask &= WordMask - 1U)
	{
		const uint32 MaskWordIndex = Entry.MaskWordBase + static_cast<uint32>(FPlatformMath::CountTrailingZeros64(WordMask));
		for (uint64 Word = Words[WordIndex]; Word != 0; Word &= Word - 1U)
		{
			Functor(MaskWordIndex * 64U + static_cast<uint32>(FPlatformMath::CountTrailingZeros64(Word)));
		}
		++WordIndex;
	}
}

}
