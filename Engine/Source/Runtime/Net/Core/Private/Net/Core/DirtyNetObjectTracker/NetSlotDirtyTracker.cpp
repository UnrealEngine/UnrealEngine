// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/Core/DirtyNetObjectTracker/NetSlotDirtyTracker.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/AlignmentTemplates.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AssertionMacros.h"
#include "Net/Core/NetBitArray.h"

namespace UE::Net
{

namespace Private::NetSlotDirtyTracker
{

static bool bUseSlotDirtyTracker = true;
static FAutoConsoleVariableRef CVarUseSlotDirtyTracker(
	TEXT("net.Iris.UseSlotDirtyTracker"),
	bUseSlotDirtyTracker,
	TEXT("When true push model marks of objects replicated by Iris set bits in a slot owned by each object instead of being gathered in a map, which also allows push model support for objects whose replicated state has several owners. Read when the first replication system is created."),
	ECVF_Default);

static bool bUseMultiOwnerPushModel = true;
static FAutoConsoleVariableRef CVarUseMultiOwnerPushModel(
	TEXT("net.Iris.SlotDirtyTracker.UseMultiOwnerPushModel"),
	bUseMultiOwnerPushModel,
	TEXT("When true objects whose replicated state has several push based owners rely on push model marks, otherwise they poll all their state. Requires net.Iris.UseSlotDirtyTracker. Read when the first replication system is created."),
	ECVF_Default);

static int32 MaxInboxBytes = 1024 * 1024;
static FAutoConsoleVariableRef CVarMaxInboxBytes(
	TEXT("net.Iris.SlotDirtyTracker.MaxInboxBytes"),
	MaxInboxBytes,
	TEXT("Size in bytes of the dirty entries waiting for a subscriber above which another subscriber's collect applies them, unless the waiting subscriber is collecting or the other collect is in a transaction."),
	ECVF_Default);

static int32 MaxPooledMaskWords = 16;
static FAutoConsoleVariableRef CVarMaxPooledMaskWords(
	TEXT("net.Iris.SlotDirtyTracker.MaxPooledMaskWords"),
	MaxPooledMaskWords,
	TEXT("Largest slot mask, in 64-bit words, kept in the shared mask pool. Larger masks get an allocation of their own. Applies to slots allocated after a change."),
	ECVF_Default);

constexpr uint32 SlotsPerChunkLog2 = 14U;
constexpr uint32 SlotsPerChunk = 1U << SlotsPerChunkLog2;
constexpr uint32 MaxSlotChunkCount = 256U;
constexpr uint32 MaxSlotCount = SlotsPerChunk * MaxSlotChunkCount;
constexpr uint32 LeafWordsPerChunk = SlotsPerChunk / 64U;
constexpr uint32 SummaryWordsPerChunk = LeafWordsPerChunk / 64U;
constexpr uint32 ChunkWordCount = MaxSlotChunkCount / 64U;

constexpr uint32 MaskWordsPerChunkLog2 = 16U;
constexpr uint32 MaskWordsPerChunk = 1U << MaskWordsPerChunkLog2;
constexpr uint32 MaxMaskChunkCount = 256U;
constexpr uint32 MaxMaskWordsPerSlot = FNetSlotDirtyTracker::MaxBitCount / 64U;
constexpr uint32 InlineMaskWordCount = 3U;
constexpr uint32 MaxPooledMaskWordsLimit = 64U;

constexpr uint32 MaskBlocksPerChunkLog2 = 10U;
constexpr uint32 MaskBlocksPerChunk = 1U << MaskBlocksPerChunkLog2;
constexpr uint32 MaxMaskBlockChunkCount = 64U;

// Keeps slot ids within FNetSlotId::MaxValueBits. The upper half of a slot id is then never all ones, which FNetPushObjectId treats as a legacy push id.
constexpr uint32 MaxGeneration = (1U << FNetSlotId::GenerationBits) - 1U;

constexpr uint32 BatchEntryMaxWordCount = 64U;

static_assert(FNetSlotDirtyTracker::MaxSubscriberCount < (1U << 16U), "Per slot subscriber counts are 16 bits.");
static_assert(MaxSlotCount <= (1U << FNetSlotId::IndexBits), "Slot indices don't fit the index bits of slot ids.");
static_assert(BatchEntryMaxWordCount <= 64U, "Batch entries describe stored words with a 64-bit mask.");

struct FSlotMeta
{
	static constexpr uint32 WordOffsetBits = 24U;
	static constexpr uint32 WordCountShift = WordOffsetBits;
	static constexpr uint32 WordCountBits = 11U;
	static constexpr uint32 AllocatedBlockShift = WordCountShift + WordCountBits;
	static constexpr uint32 GenerationShift = 40U;

	/** WordOffset is a pool word offset, or the index of an allocated block if bIsAllocatedBlock is set. */
	static uint64 Make(uint32 Generation, uint32 WordOffset, uint32 WordCount, bool bIsAllocatedBlock)
	{
		return (uint64(Generation) << GenerationShift) | (uint64(bIsAllocatedBlock) << AllocatedBlockShift) | (uint64(WordCount) << WordCountShift) | uint64(WordOffset);
	}

	static uint32 GetWordOffset(uint64 Meta)
	{
		return static_cast<uint32>(Meta & ((1ULL << WordOffsetBits) - 1U));
	}

	static uint32 GetWordCount(uint64 Meta)
	{
		return static_cast<uint32>((Meta >> WordCountShift) & ((1ULL << WordCountBits) - 1U));
	}

	static bool IsAllocatedBlock(uint64 Meta)
	{
		return ((Meta >> AllocatedBlockShift) & 1U) != 0U;
	}

	static uint32 GetGeneration(uint64 Meta)
	{
		return static_cast<uint32>(Meta >> GenerationShift);
	}
};

static_assert(MaxMaskChunkCount * MaskWordsPerChunk <= (1U << FSlotMeta::WordOffsetBits), "Mask word offsets don't fit the slot metadata.");
static_assert(MaxMaskBlockChunkCount * MaskBlocksPerChunk <= (1U << FSlotMeta::WordOffsetBits), "Mask block indices don't fit the slot metadata.");
static_assert(MaxMaskWordsPerSlot < (1U << FSlotMeta::WordCountBits), "Mask word count doesn't fit the slot metadata.");
static_assert(FSlotMeta::AllocatedBlockShift < FSlotMeta::GenerationShift && FSlotMeta::GenerationShift + FNetSlotId::GenerationBits <= 64U, "Generations don't fit the slot metadata.");

// Keeps the metadata and the mask of a slot of up to 192 bits in one cache line.
struct alignas(32) FSlotEntry
{
	std::atomic<uint64> Meta{0U};
	// Words after the inline ones are in the mask pool or in an allocated block, as the metadata says.
	std::atomic<uint64> InlineMaskWords[InlineMaskWordCount] = {};
};

static_assert(sizeof(FSlotEntry) == 32U, "Slot entries must not straddle cache lines.");

// A subscriber's subscriptions to the slots of one chunk.
struct FChunkSubscription
{
	FNetSlotDirtyTracker::FSubscriberId SubscriberId = FNetSlotDirtyTracker::InvalidSubscriberId;
	uint32 SlotCount = 0U;
	TUniquePtr<uint64[]> SlotWords;
};

struct FSlotChunk
{
	FSlotEntry Entries[SlotsPerChunk];
	std::atomic<uint64> DirtyLeafWords[LeafWordsPerChunk] = {};
	std::atomic<uint64> DirtySummaryWords[SummaryWordsPerChunk] = {};
	// Guarded by the tracker mutex.
	uint16 SubscriberCounts[SlotsPerChunk] = {};
	TArray<FChunkSubscription> Subscriptions;
};

struct FMaskBlockChunk
{
	std::atomic<std::atomic<uint64>*> Blocks[MaskBlocksPerChunk] = {};
};

enum class ESubscriberState : uint8
{
	Unregistered,
	Idle,
	Busy,
};

struct FSubscriber
{
	INetSlotDirtySubscriber* Callback = nullptr;
	FNetSlotDirtyBatch Inbox;
	FNetSlotDirtyBatch InFlight;
	// Lets unregistering stop once all subscriptions are removed.
	uint32 SubscriptionCount = 0U;
	ESubscriberState State = ESubscriberState::Unregistered;
};

struct FSubscribeResult
{
	FNetSlotId SlotId;
	bool bAddedSubscription = false;
	bool bCancelledPendingUnsubscribe = false;
};

enum class EPendingUnsubscribe : uint8
{
	NotSubscribed,
	KeepsSlot,
	ReleasesSlot,
};

inline uint32 GetLowestSetBitIndex(uint64 Value)
{
	return static_cast<uint32>(FPlatformMath::CountTrailingZeros64(Value));
}

inline uint64 MakePendingUnsubscribeKey(uint32 SlotIndex, FNetSlotDirtyTracker::FSubscriberId SubscriberId)
{
	return (uint64(SlotIndex) << 32U) | uint64(SubscriberId);
}

inline uint32 GetLocalSlotIndex(uint32 SlotIndex)
{
	return SlotIndex & (SlotsPerChunk - 1U);
}

inline FSlotEntry& GetSlotEntry(FSlotChunk& Chunk, uint32 SlotIndex)
{
	return Chunk.Entries[GetLocalSlotIndex(SlotIndex)];
}

inline bool IsSlotBitSet(const uint64* SlotWords, uint32 LocalSlotIndex)
{
	return (SlotWords[LocalSlotIndex >> 6U] & (1ULL << (LocalSlotIndex & 63U))) != 0U;
}

inline int32 FindSubscriptionIndex(const FSlotChunk& Chunk, FNetSlotDirtyTracker::FSubscriberId SubscriberId)
{
	return Chunk.Subscriptions.IndexOfByPredicate([SubscriberId](const FChunkSubscription& Subscription) { return Subscription.SubscriberId == SubscriberId; });
}

inline uint32 GetMaxPooledMaskWordCount()
{
	return static_cast<uint32>(FMath::Clamp(MaxPooledMaskWords, static_cast<int32>(InlineMaskWordCount), static_cast<int32>(MaxPooledMaskWordsLimit)));
}

// Also when the bits are already set, since only a read-modify-write orders the mark with a collect exchanging the word.
inline void MarkMaskWord(std::atomic<uint64>& Word, uint64 BitMask)
{
	Word.fetch_or(BitMask, std::memory_order_acq_rel);
}

}

class Private::FNetSlotDirtyTrackerImpl
{
public:
	using FSlotChunk = NetSlotDirtyTracker::FSlotChunk;
	using FSlotEntry = NetSlotDirtyTracker::FSlotEntry;
	using FChunkSubscription = NetSlotDirtyTracker::FChunkSubscription;
	using FMaskBlockChunk = NetSlotDirtyTracker::FMaskBlockChunk;
	using FSubscriber = NetSlotDirtyTracker::FSubscriber;
	using ESubscriberState = NetSlotDirtyTracker::ESubscriberState;
	using FSubscribeResult = NetSlotDirtyTracker::FSubscribeResult;
	using EPendingUnsubscribe = NetSlotDirtyTracker::EPendingUnsubscribe;
	using FSubscriberId = FNetSlotDirtyTracker::FSubscriberId;

	static constexpr FSubscriberId InvalidSubscriberId = FNetSlotDirtyTracker::InvalidSubscriberId;
	static constexpr uint32 MaxSubscriberCount = FNetSlotDirtyTracker::MaxSubscriberCount;

	~FNetSlotDirtyTrackerImpl();

	void Mark(FNetSlotId SlotId, uint32 FirstBit, uint32 LastBit);
	void MarkBit(FNetSlotId SlotId, uint32 Bit);

	FSubscriberId RegisterSubscriber(INetSlotDirtySubscriber* Subscriber);
	void UnregisterSubscriber(FSubscriberId SubscriberId);

	void AddUser();
	void RemoveUser();

	AUTORTFM_OPEN FSubscribeResult Subscribe(FSubscriberId SubscriberId, FNetSlotId ExistingSlotId, uint32 BitCount);
	AUTORTFM_OPEN bool Unsubscribe(FSubscriberId SubscriberId, FNetSlotId SlotId);

	/** Starts an unsubscribe that CompletePendingUnsubscribe finishes. The subscriber keeps receiving the slot's marks until then. */
	AUTORTFM_OPEN EPendingUnsubscribe BeginPendingUnsubscribe(FSubscriberId SubscriberId, FNetSlotId SlotId);
	AUTORTFM_OPEN void CompletePendingUnsubscribe(FSubscriberId SubscriberId, FNetSlotId SlotId);
	AUTORTFM_OPEN void CancelPendingUnsubscribe(FSubscriberId SubscriberId, FNetSlotId SlotId);

	AUTORTFM_OPEN const FNetSlotDirtyBatch* BeginCollect(FSubscriberId SubscriberId, INetSlotDirtySubscriber*& OutCallback);
	AUTORTFM_OPEN void ReleaseInFlight(FSubscriberId SubscriberId);
	AUTORTFM_OPEN void ReturnInFlight(FSubscriberId SubscriberId);
	AUTORTFM_OPEN void SetIdle(FSubscriberId SubscriberId);

	FSlotEntry* FindLiveSlot(FNetSlotId SlotId) const;

private:
	FSlotChunk* FindSlotChunk(uint32 SlotIndex) const;
	FSlotChunk& GetSlotChunkLocked(uint32 SlotIndex) const;
	std::atomic<uint64>& GetPoolMaskWord(uint32 PoolWordIndex);
	std::atomic<uint64>* GetMaskBlock(uint32 BlockIndex);
	std::atomic<uint64>& GetMaskWord(FSlotEntry& Entry, uint64 Meta, uint32 WordIndex);
	void MarkSlotDirty(FSlotChunk& Chunk, uint32 SlotIndex);

	bool IsRegisteredSubscriberLocked(FSubscriberId SubscriberId) const;
	bool HasSubscriberLocked(uint32 SlotIndex, FSubscriberId SubscriberId) const;
	uint32 GetSubscriberCountLocked(uint32 SlotIndex) const;
	void AddSubscriberLocked(uint32 SlotIndex, FSubscriberId SubscriberId);
	/** Returns false if the subscriber wasn't subscribed. Also ends a pending unsubscribe. */
	bool RemoveSubscriberLocked(uint32 SlotIndex, FSubscriberId SubscriberId);
	void DeliverLocked(FSubscriberId SubscriberId, FNetSlotId SlotId, uint32 MaskWordBase, uint64 WordMask, TConstArrayView<uint64> Words);
	FNetSlotId AllocateSlotLocked(uint32 BitCount);
	void FreeSlotLocked(FSlotEntry& Entry, uint32 SlotIndex);
	bool AllocatePoolMaskWordsLocked(uint32 PoolWordCount, uint32& OutWordOffset);
	bool AllocateMaskBlockLocked(uint32 BlockWordCount, uint32& OutBlockIndex);
	void HarvestLocked();
	void HarvestLeafWordLocked(FSlotChunk& Chunk, uint32 ChunkIndex, uint32 LeafWordIndex, uint64 LeafBits);

	// Chunk pointers are read without the mutex by marks and written with it.
	std::atomic<FSlotChunk*> SlotChunks[Private::NetSlotDirtyTracker::MaxSlotChunkCount] = {};
	std::atomic<std::atomic<uint64>*> MaskChunks[Private::NetSlotDirtyTracker::MaxMaskChunkCount] = {};
	// Blocks for masks above the pooled size. Blocks are kept for reuse until the tracker is destroyed, so marks racing a release never write freed memory.
	std::atomic<FMaskBlockChunk*> MaskBlockChunks[Private::NetSlotDirtyTracker::MaxMaskBlockChunkCount] = {};

	// Top level of the dirty slot bitset, set by marks and cleared by collect.
	std::atomic<uint64> DirtyChunkWords[Private::NetSlotDirtyTracker::ChunkWordCount] = {};

	UE::FMutex Mutex;
	FNetBitArray AllocatedSlots;
	// Indexed by the number of pool words, the slot's word count minus the inline ones.
	TArray<uint32> FreeMaskWordOffsets[Private::NetSlotDirtyTracker::MaxPooledMaskWordsLimit - Private::NetSlotDirtyTracker::InlineMaskWordCount + 1U];
	uint32 NextMaskWordOffset = 0U;
	// Free block indices keyed by the block's word count.
	TMap<uint32, TArray<uint32>> FreeMaskBlockIndices;
	uint32 NextMaskBlockIndex = 0U;
	// Indexed by subscriber id. Allocated individually so growing the array doesn't move the batches collects read outside the mutex.
	TArray<TUniquePtr<FSubscriber>> Subscribers;
	// Subscriptions whose unsubscribe completes when its transaction commits, keyed by MakePendingUnsubscribeKey.
	TSet<uint64> PendingUnsubscribes;
	// Words taken from the slots of one leaf word during a collect, kept to reuse their allocations.
	TArray<FNetSlotDirtyBatch::FEntry> HarvestedEntries;
	TArray<uint64> HarvestedWords;
	uint32 UserCount = 0U;
};

Private::FNetSlotDirtyTrackerImpl* FNetSlotDirtyTracker::Instance = nullptr;
std::atomic<uint32> FNetSlotDirtyTracker::State{0U};
std::atomic<bool> FNetSlotDirtyTracker::bIsMultiOwnerPushModelEnabled{false};

void FNetSlotDirtyBatch::Reset()
{
	Entries.Reset();
	Words.Reset();
}

void FNetSlotDirtyBatch::Append(const FNetSlotDirtyBatch& Other)
{
	const uint32 WordBase = static_cast<uint32>(Words.Num());
	Entries.Reserve(Entries.Num() + Other.Entries.Num());
	for (FEntry Entry : Other.Entries)
	{
		Entry.FirstWordIndex += WordBase;
		Entries.Add(Entry);
	}
	Words.Append(Other.Words);
}

Private::FNetSlotDirtyTrackerImpl::~FNetSlotDirtyTrackerImpl()
{
	for (std::atomic<FSlotChunk*>& Chunk : SlotChunks)
	{
		delete Chunk.load(std::memory_order_relaxed);
	}

	for (std::atomic<std::atomic<uint64>*>& Chunk : MaskChunks)
	{
		delete[] Chunk.load(std::memory_order_relaxed);
	}

	for (std::atomic<FMaskBlockChunk*>& BlockChunk : MaskBlockChunks)
	{
		if (FMaskBlockChunk* Chunk = BlockChunk.load(std::memory_order_relaxed))
		{
			for (std::atomic<std::atomic<uint64>*>& Block : Chunk->Blocks)
			{
				delete[] Block.load(std::memory_order_relaxed);
			}
			delete Chunk;
		}
	}
}

Private::NetSlotDirtyTracker::FSlotChunk* Private::FNetSlotDirtyTrackerImpl::FindSlotChunk(uint32 SlotIndex) const
{
	using namespace Private::NetSlotDirtyTracker;

	const uint32 ChunkIndex = SlotIndex >> SlotsPerChunkLog2;
	return ChunkIndex < MaxSlotChunkCount ? SlotChunks[ChunkIndex].load(std::memory_order_acquire) : nullptr;
}

Private::NetSlotDirtyTracker::FSlotChunk& Private::FNetSlotDirtyTrackerImpl::GetSlotChunkLocked(uint32 SlotIndex) const
{
	using namespace Private::NetSlotDirtyTracker;

	return *SlotChunks[SlotIndex >> SlotsPerChunkLog2].load(std::memory_order_relaxed);
}

std::atomic<uint64>& Private::FNetSlotDirtyTrackerImpl::GetPoolMaskWord(uint32 PoolWordIndex)
{
	using namespace Private::NetSlotDirtyTracker;

	// A live slot's words are published before its metadata, so the chunk exists for any word a valid metadata refers to.
	return MaskChunks[PoolWordIndex >> MaskWordsPerChunkLog2].load(std::memory_order_acquire)[PoolWordIndex & (MaskWordsPerChunk - 1U)];
}

std::atomic<uint64>* Private::FNetSlotDirtyTrackerImpl::GetMaskBlock(uint32 BlockIndex)
{
	using namespace Private::NetSlotDirtyTracker;

	// Published before the metadata of the slot using it, like pool chunks.
	return MaskBlockChunks[BlockIndex >> MaskBlocksPerChunkLog2].load(std::memory_order_acquire)->Blocks[BlockIndex & (MaskBlocksPerChunk - 1U)].load(std::memory_order_acquire);
}

std::atomic<uint64>& Private::FNetSlotDirtyTrackerImpl::GetMaskWord(FSlotEntry& Entry, uint64 Meta, uint32 WordIndex)
{
	using namespace Private::NetSlotDirtyTracker;

	if (WordIndex < InlineMaskWordCount)
	{
		return Entry.InlineMaskWords[WordIndex];
	}

	const uint32 ExternalWordIndex = WordIndex - InlineMaskWordCount;
	return FSlotMeta::IsAllocatedBlock(Meta) ? GetMaskBlock(FSlotMeta::GetWordOffset(Meta))[ExternalWordIndex] : GetPoolMaskWord(FSlotMeta::GetWordOffset(Meta) + ExternalWordIndex);
}

void Private::FNetSlotDirtyTrackerImpl::Mark(FNetSlotId SlotId, uint32 FirstBit, uint32 LastBit)
{
	using namespace Private::NetSlotDirtyTracker;

	const uint32 SlotIndex = SlotId.GetIndex();
	FSlotChunk* Chunk = FindSlotChunk(SlotIndex);
	if (Chunk == nullptr)
	{
		return;
	}

	FSlotEntry& Entry = GetSlotEntry(*Chunk, SlotIndex);
	const uint64 Meta = Entry.Meta.load(std::memory_order_acquire);
	const uint32 BitCount = FSlotMeta::GetWordCount(Meta) * 64U;
	if (BitCount == 0U || FSlotMeta::GetGeneration(Meta) != SlotId.GetGeneration())
	{
		return;
	}

	const uint32 LastBitInRange = FMath::Min(LastBit, BitCount - 1U);
	if (FirstBit > LastBitInRange)
	{
		return;
	}

	const uint32 LastWordIndex = LastBitInRange >> 6U;
	for (uint32 WordIndex = FirstBit >> 6U; WordIndex <= LastWordIndex; ++WordIndex)
	{
		const uint32 WordFirstBit = FMath::Max(FirstBit, WordIndex * 64U) & 63U;
		const uint32 WordLastBit = FMath::Min(LastBitInRange, WordIndex * 64U + 63U) & 63U;
		MarkMaskWord(GetMaskWord(Entry, Meta, WordIndex), (~0ULL << WordFirstBit) & (~0ULL >> (63U - WordLastBit)));
	}

	// Also when the mask bits were already set, since a mark racing a slot release can leave a bit in reused words without marking that slot.
	MarkSlotDirty(*Chunk, SlotIndex);
}

void Private::FNetSlotDirtyTrackerImpl::MarkBit(FNetSlotId SlotId, uint32 Bit)
{
	using namespace Private::NetSlotDirtyTracker;

	const uint32 SlotIndex = SlotId.GetIndex();
	FSlotChunk* Chunk = FindSlotChunk(SlotIndex);
	if (Chunk == nullptr)
	{
		return;
	}

	FSlotEntry& Entry = GetSlotEntry(*Chunk, SlotIndex);
	const uint64 Meta = Entry.Meta.load(std::memory_order_acquire);
	if (Bit >= FSlotMeta::GetWordCount(Meta) * 64U || FSlotMeta::GetGeneration(Meta) != SlotId.GetGeneration())
	{
		return;
	}

	MarkMaskWord(GetMaskWord(Entry, Meta, Bit >> 6U), 1ULL << (Bit & 63U));
	MarkSlotDirty(*Chunk, SlotIndex);
}

void Private::FNetSlotDirtyTrackerImpl::MarkSlotDirty(FSlotChunk& Chunk, uint32 SlotIndex)
{
	using namespace Private::NetSlotDirtyTracker;

	// The mark that sets the first bit of a word also sets the bit one level up. Collect clears the levels top down.
	// The leaf load can be relaxed, since the caller's mask word update acquired any earlier harvest of this slot.
	const uint32 LocalIndex = SlotIndex & (SlotsPerChunk - 1U);
	const uint32 LeafWordIndex = LocalIndex >> 6U;
	const uint64 LeafBit = 1ULL << (LocalIndex & 63U);
	std::atomic<uint64>& LeafWord = Chunk.DirtyLeafWords[LeafWordIndex];
	if ((LeafWord.load(std::memory_order_relaxed) & LeafBit) != 0U || LeafWord.fetch_or(LeafBit, std::memory_order_acq_rel) != 0U)
	{
		return;
	}

	if (Chunk.DirtySummaryWords[LeafWordIndex >> 6U].fetch_or(1ULL << (LeafWordIndex & 63U), std::memory_order_acq_rel) != 0U)
	{
		return;
	}

	const uint32 ChunkIndex = SlotIndex >> SlotsPerChunkLog2;
	DirtyChunkWords[ChunkIndex >> 6U].fetch_or(1ULL << (ChunkIndex & 63U), std::memory_order_acq_rel);
}

FNetSlotDirtyTracker::FSubscriberId Private::FNetSlotDirtyTrackerImpl::RegisterSubscriber(INetSlotDirtySubscriber* Subscriber)
{
	UE::TUniqueLock Lock(Mutex);

	for (FSubscriberId SubscriberId = 0U; SubscriberId < MaxSubscriberCount; ++SubscriberId)
	{
		if (SubscriberId == static_cast<uint32>(Subscribers.Num()))
		{
			Subscribers.Add(MakeUnique<FSubscriber>());
		}

		FSubscriber& Entry = *Subscribers[SubscriberId];
		if (Entry.State == ESubscriberState::Unregistered)
		{
			Entry.Callback = Subscriber;
			Entry.State = ESubscriberState::Idle;
			return SubscriberId;
		}
	}

	ensureMsgf(false, TEXT("FNetSlotDirtyTracker supports at most %u subscribers."), MaxSubscriberCount);
	return InvalidSubscriberId;
}

void Private::FNetSlotDirtyTrackerImpl::AddUser()
{
	UE::TUniqueLock Lock(Mutex);

	if (UserCount++ == 0U)
	{
		FNetSlotDirtyTracker::SetEnabled(NetSlotDirtyTracker::bUseSlotDirtyTracker);
		FNetSlotDirtyTracker::bIsMultiOwnerPushModelEnabled.store(NetSlotDirtyTracker::bUseSlotDirtyTracker && NetSlotDirtyTracker::bUseMultiOwnerPushModel, std::memory_order_relaxed);
	}
}

void Private::FNetSlotDirtyTrackerImpl::RemoveUser()
{
	UE::TUniqueLock Lock(Mutex);

	if (ensure(UserCount > 0U))
	{
		--UserCount;
	}
}

void Private::FNetSlotDirtyTrackerImpl::UnregisterSubscriber(FSubscriberId SubscriberId)
{
	using namespace Private::NetSlotDirtyTracker;

	UE::TUniqueLock Lock(Mutex);

	if (!IsRegisteredSubscriberLocked(SubscriberId))
	{
		return;
	}

	FSubscriber& Entry = *Subscribers[SubscriberId];
	for (uint32 ChunkIndex = 0U; ChunkIndex < MaxSlotChunkCount && Entry.SubscriptionCount > 0U; ++ChunkIndex)
	{
		FSlotChunk* Chunk = SlotChunks[ChunkIndex].load(std::memory_order_relaxed);
		const int32 SubscriptionIndex = Chunk != nullptr ? FindSubscriptionIndex(*Chunk, SubscriberId) : INDEX_NONE;
		if (SubscriptionIndex == INDEX_NONE)
		{
			continue;
		}

		const FChunkSubscription Subscription = MoveTemp(Chunk->Subscriptions[SubscriptionIndex]);
		Chunk->Subscriptions.RemoveAtSwap(SubscriptionIndex, EAllowShrinking::No);
		Entry.SubscriptionCount -= Subscription.SlotCount;
		for (uint32 LeafWordIndex = 0U; LeafWordIndex < LeafWordsPerChunk; ++LeafWordIndex)
		{
			for (uint64 SlotBits = Subscription.SlotWords[LeafWordIndex]; SlotBits != 0U; SlotBits &= SlotBits - 1U)
			{
				const uint32 LocalIndex = LeafWordIndex * 64U + GetLowestSetBitIndex(SlotBits);
				const uint32 SlotIndex = (ChunkIndex << SlotsPerChunkLog2) | LocalIndex;
				PendingUnsubscribes.Remove(MakePendingUnsubscribeKey(SlotIndex, SubscriberId));
				if (--Chunk->SubscriberCounts[LocalIndex] == 0U)
				{
					FreeSlotLocked(Chunk->Entries[LocalIndex], SlotIndex);
				}
			}
		}
	}

	Entry.Callback = nullptr;
	Entry.Inbox.Reset();
	Entry.InFlight.Reset();
	Entry.State = ESubscriberState::Unregistered;
}

Private::NetSlotDirtyTracker::FSubscribeResult Private::FNetSlotDirtyTrackerImpl::Subscribe(FSubscriberId SubscriberId, FNetSlotId ExistingSlotId, uint32 BitCount)
{
	FSubscribeResult Result;

	UE::TUniqueLock Lock(Mutex);

	if (!IsRegisteredSubscriberLocked(SubscriberId))
	{
		return Result;
	}

	FNetSlotId SlotId = ExistingSlotId;
	FSlotEntry* Entry = FindLiveSlot(SlotId);
	if (Entry == nullptr)
	{
		SlotId = AllocateSlotLocked(BitCount);
		Entry = FindLiveSlot(SlotId);
		if (Entry == nullptr)
		{
			return Result;
		}
	}

	// Rebuilt so that bits a user put between the index and the generation aren't returned.
	const uint32 SlotIndex = SlotId.GetIndex();
	Result.SlotId = FNetSlotId(SlotIndex, SlotId.GetGeneration());
	if (HasSubscriberLocked(SlotIndex, SubscriberId))
	{
		Result.bCancelledPendingUnsubscribe = PendingUnsubscribes.Remove(NetSlotDirtyTracker::MakePendingUnsubscribeKey(SlotIndex, SubscriberId)) > 0;
	}
	else
	{
		AddSubscriberLocked(SlotIndex, SubscriberId);
		Result.bAddedSubscription = true;
	}

	return Result;
}

bool Private::FNetSlotDirtyTrackerImpl::Unsubscribe(FSubscriberId SubscriberId, FNetSlotId SlotId)
{
	UE::TUniqueLock Lock(Mutex);

	FSlotEntry* Entry = FindLiveSlot(SlotId);
	if (Entry == nullptr || !RemoveSubscriberLocked(SlotId.GetIndex(), SubscriberId) || GetSubscriberCountLocked(SlotId.GetIndex()) != 0U)
	{
		return false;
	}

	FreeSlotLocked(*Entry, SlotId.GetIndex());
	return true;
}

Private::NetSlotDirtyTracker::EPendingUnsubscribe Private::FNetSlotDirtyTrackerImpl::BeginPendingUnsubscribe(FSubscriberId SubscriberId, FNetSlotId SlotId)
{
	UE::TUniqueLock Lock(Mutex);

	if (FindLiveSlot(SlotId) == nullptr || !HasSubscriberLocked(SlotId.GetIndex(), SubscriberId))
	{
		return EPendingUnsubscribe::NotSubscribed;
	}

	bool bWasPending = false;
	PendingUnsubscribes.Add(NetSlotDirtyTracker::MakePendingUnsubscribeKey(SlotId.GetIndex(), SubscriberId), &bWasPending);
	if (bWasPending)
	{
		return EPendingUnsubscribe::NotSubscribed;
	}

	// Other pending unsubscribes can still be cancelled, so they keep the slot.
	return GetSubscriberCountLocked(SlotId.GetIndex()) == 1U ? EPendingUnsubscribe::ReleasesSlot : EPendingUnsubscribe::KeepsSlot;
}

void Private::FNetSlotDirtyTrackerImpl::CompletePendingUnsubscribe(FSubscriberId SubscriberId, FNetSlotId SlotId)
{
	UE::TUniqueLock Lock(Mutex);

	FSlotEntry* Entry = FindLiveSlot(SlotId);
	if (Entry == nullptr || !PendingUnsubscribes.Contains(NetSlotDirtyTracker::MakePendingUnsubscribeKey(SlotId.GetIndex(), SubscriberId)))
	{
		return;
	}

	if (RemoveSubscriberLocked(SlotId.GetIndex(), SubscriberId) && GetSubscriberCountLocked(SlotId.GetIndex()) == 0U)
	{
		FreeSlotLocked(*Entry, SlotId.GetIndex());
	}
}

void Private::FNetSlotDirtyTrackerImpl::CancelPendingUnsubscribe(FSubscriberId SubscriberId, FNetSlotId SlotId)
{
	UE::TUniqueLock Lock(Mutex);

	if (FindLiveSlot(SlotId) != nullptr)
	{
		PendingUnsubscribes.Remove(NetSlotDirtyTracker::MakePendingUnsubscribeKey(SlotId.GetIndex(), SubscriberId));
	}
}

const FNetSlotDirtyBatch* Private::FNetSlotDirtyTrackerImpl::BeginCollect(FSubscriberId SubscriberId, INetSlotDirtySubscriber*& OutCallback)
{
	UE::TUniqueLock Lock(Mutex);

	if (!IsRegisteredSubscriberLocked(SubscriberId))
	{
		return nullptr;
	}

	// Set before harvesting so the collector's own inbox is never applied during it.
	FSubscriber& Subscriber = *Subscribers[SubscriberId];
	Subscriber.State = ESubscriberState::Busy;

	HarvestLocked();

	// Entries of an earlier collect in the same transaction stay in flight until it completes, so they are delivered again.
	if (Subscriber.InFlight.IsEmpty())
	{
		Swap(Subscriber.InFlight, Subscriber.Inbox);
	}
	else
	{
		Subscriber.InFlight.Append(Subscriber.Inbox);
	}
	Subscriber.Inbox.Reset();

	OutCallback = Subscriber.Callback;
	return &Subscriber.InFlight;
}

void Private::FNetSlotDirtyTrackerImpl::ReleaseInFlight(FSubscriberId SubscriberId)
{
	UE::TUniqueLock Lock(Mutex);

	if (IsRegisteredSubscriberLocked(SubscriberId))
	{
		Subscribers[SubscriberId]->InFlight.Reset();
	}
}

void Private::FNetSlotDirtyTrackerImpl::ReturnInFlight(FSubscriberId SubscriberId)
{
	UE::TUniqueLock Lock(Mutex);

	if (IsRegisteredSubscriberLocked(SubscriberId))
	{
		FSubscriber& Subscriber = *Subscribers[SubscriberId];
		Subscriber.Inbox.Append(Subscriber.InFlight);
		Subscriber.InFlight.Reset();
		Subscriber.State = ESubscriberState::Idle;
	}
}

void Private::FNetSlotDirtyTrackerImpl::SetIdle(FSubscriberId SubscriberId)
{
	UE::TUniqueLock Lock(Mutex);

	if (IsRegisteredSubscriberLocked(SubscriberId))
	{
		Subscribers[SubscriberId]->State = ESubscriberState::Idle;
	}
}

Private::NetSlotDirtyTracker::FSlotEntry* Private::FNetSlotDirtyTrackerImpl::FindLiveSlot(FNetSlotId SlotId) const
{
	using namespace Private::NetSlotDirtyTracker;

	// No slot has the generation of the invalid id. The word count of the metadata is non-zero exactly while the slot is allocated.
	const uint32 SlotIndex = SlotId.GetIndex();
	FSlotChunk* Chunk = FindSlotChunk(SlotIndex);
	if (Chunk == nullptr)
	{
		return nullptr;
	}

	FSlotEntry& Entry = GetSlotEntry(*Chunk, SlotIndex);
	const uint64 Meta = Entry.Meta.load(std::memory_order_acquire);
	return (FSlotMeta::GetWordCount(Meta) != 0U && FSlotMeta::GetGeneration(Meta) == SlotId.GetGeneration()) ? &Entry : nullptr;
}

bool Private::FNetSlotDirtyTrackerImpl::IsRegisteredSubscriberLocked(FSubscriberId SubscriberId) const
{
	return SubscriberId < static_cast<uint32>(Subscribers.Num()) && Subscribers[SubscriberId]->State != ESubscriberState::Unregistered;
}

bool Private::FNetSlotDirtyTrackerImpl::HasSubscriberLocked(uint32 SlotIndex, FSubscriberId SubscriberId) const
{
	using namespace Private::NetSlotDirtyTracker;

	const FSlotChunk& Chunk = GetSlotChunkLocked(SlotIndex);
	const int32 SubscriptionIndex = FindSubscriptionIndex(Chunk, SubscriberId);
	return SubscriptionIndex != INDEX_NONE && IsSlotBitSet(Chunk.Subscriptions[SubscriptionIndex].SlotWords.Get(), GetLocalSlotIndex(SlotIndex));
}

uint32 Private::FNetSlotDirtyTrackerImpl::GetSubscriberCountLocked(uint32 SlotIndex) const
{
	using namespace Private::NetSlotDirtyTracker;

	return GetSlotChunkLocked(SlotIndex).SubscriberCounts[GetLocalSlotIndex(SlotIndex)];
}

void Private::FNetSlotDirtyTrackerImpl::AddSubscriberLocked(uint32 SlotIndex, FSubscriberId SubscriberId)
{
	using namespace Private::NetSlotDirtyTracker;

	FSlotChunk& Chunk = GetSlotChunkLocked(SlotIndex);
	int32 SubscriptionIndex = FindSubscriptionIndex(Chunk, SubscriberId);
	if (SubscriptionIndex == INDEX_NONE)
	{
		SubscriptionIndex = Chunk.Subscriptions.AddDefaulted();
		Chunk.Subscriptions[SubscriptionIndex].SubscriberId = SubscriberId;
		Chunk.Subscriptions[SubscriptionIndex].SlotWords = MakeUnique<uint64[]>(LeafWordsPerChunk);
	}

	FChunkSubscription& Subscription = Chunk.Subscriptions[SubscriptionIndex];
	const uint32 LocalIndex = GetLocalSlotIndex(SlotIndex);
	Subscription.SlotWords[LocalIndex >> 6U] |= 1ULL << (LocalIndex & 63U);
	++Subscription.SlotCount;
	++Chunk.SubscriberCounts[LocalIndex];
	++Subscribers[SubscriberId]->SubscriptionCount;
}

bool Private::FNetSlotDirtyTrackerImpl::RemoveSubscriberLocked(uint32 SlotIndex, FSubscriberId SubscriberId)
{
	using namespace Private::NetSlotDirtyTracker;

	FSlotChunk& Chunk = GetSlotChunkLocked(SlotIndex);
	const int32 SubscriptionIndex = FindSubscriptionIndex(Chunk, SubscriberId);
	const uint32 LocalIndex = GetLocalSlotIndex(SlotIndex);
	if (SubscriptionIndex == INDEX_NONE || !IsSlotBitSet(Chunk.Subscriptions[SubscriptionIndex].SlotWords.Get(), LocalIndex))
	{
		return false;
	}

	FChunkSubscription& Subscription = Chunk.Subscriptions[SubscriptionIndex];
	Subscription.SlotWords[LocalIndex >> 6U] &= ~(1ULL << (LocalIndex & 63U));
	if (--Subscription.SlotCount == 0U)
	{
		Chunk.Subscriptions.RemoveAtSwap(SubscriptionIndex, EAllowShrinking::No);
	}

	--Chunk.SubscriberCounts[LocalIndex];
	PendingUnsubscribes.Remove(MakePendingUnsubscribeKey(SlotIndex, SubscriberId));
	--Subscribers[SubscriberId]->SubscriptionCount;
	return true;
}

void Private::FNetSlotDirtyTrackerImpl::DeliverLocked(FSubscriberId SubscriberId, FNetSlotId SlotId, uint32 MaskWordBase, uint64 WordMask, TConstArrayView<uint64> Words)
{
	using namespace Private::NetSlotDirtyTracker;

	FSubscriber& Subscriber = *Subscribers[SubscriberId];
	FNetSlotDirtyBatch& Inbox = Subscriber.Inbox;
	Inbox.Entries.Add({SlotId, WordMask, static_cast<uint32>(Inbox.Words.Num()), MaskWordBase});
	Inbox.Words.Append(Words);

	// Not in a transaction, where the subscriber's state written in the open could be partly restored by an abort.
	if (Subscriber.State == ESubscriberState::Idle && Inbox.GetByteCount() > static_cast<uint32>(MaxInboxBytes) && !AutoRTFM::IsTransactional())
	{
		Subscriber.Callback->ApplyDirtySlots(Inbox);
		Inbox.Reset();
	}
}

FNetSlotId Private::FNetSlotDirtyTrackerImpl::AllocateSlotLocked(uint32 BitCount)
{
	using namespace Private::NetSlotDirtyTracker;

	ensureMsgf(BitCount <= FNetSlotDirtyTracker::MaxBitCount, TEXT("FNetSlotDirtyTracker slots support at most %u bits, %u requested."), FNetSlotDirtyTracker::MaxBitCount, BitCount);
	const uint32 WordCount = FMath::Clamp(FMath::DivideAndRoundUp(BitCount, 64U), 1U, MaxMaskWordsPerSlot);

	uint32 SlotIndex = AllocatedSlots.FindFirstZero();
	if (SlotIndex == FNetBitArrayBase::InvalidIndex)
	{
		const uint32 SlotCapacity = AllocatedSlots.GetNumBits();
		if (SlotCapacity >= MaxSlotCount)
		{
			ensureMsgf(false, TEXT("FNetSlotDirtyTracker is out of slots (%u)."), MaxSlotCount);
			return FNetSlotId();
		}

		AllocatedSlots.SetNumBits(FMath::Min(FMath::Max(SlotCapacity * 2U, 1024U), MaxSlotCount));
		SlotIndex = AllocatedSlots.FindFirstZero(SlotCapacity);
	}

	const uint32 ChunkIndex = SlotIndex >> SlotsPerChunkLog2;
	FSlotChunk* Chunk = SlotChunks[ChunkIndex].load(std::memory_order_relaxed);
	if (Chunk == nullptr)
	{
		Chunk = new FSlotChunk();
		SlotChunks[ChunkIndex].store(Chunk, std::memory_order_release);
	}

	const uint32 ExternalWordCount = WordCount > InlineMaskWordCount ? WordCount - InlineMaskWordCount : 0U;
	const bool bIsAllocatedBlock = WordCount > GetMaxPooledMaskWordCount();
	uint32 WordOffset = 0U;
	if (ExternalWordCount > 0U && !(bIsAllocatedBlock ? AllocateMaskBlockLocked(ExternalWordCount, WordOffset) : AllocatePoolMaskWordsLocked(ExternalWordCount, WordOffset)))
	{
		ensureMsgf(false, TEXT("FNetSlotDirtyTracker is out of mask memory."));
		return FNetSlotId();
	}

	FSlotEntry& Entry = GetSlotEntry(*Chunk, SlotIndex);
	const uint64 PreviousMeta = Entry.Meta.load(std::memory_order_relaxed);
	const uint64 Meta = FSlotMeta::Make(FMath::Max(FSlotMeta::GetGeneration(PreviousMeta), 1U), WordOffset, WordCount, bIsAllocatedBlock);
	for (uint32 WordIt = 0U; WordIt < FMath::Max(WordCount, InlineMaskWordCount); ++WordIt)
	{
		GetMaskWord(Entry, Meta, WordIt).store(0U, std::memory_order_relaxed);
	}

	Entry.Meta.store(Meta, std::memory_order_release);
	AllocatedSlots.SetBit(SlotIndex);

	return FNetSlotId(SlotIndex, FSlotMeta::GetGeneration(Meta));
}

void Private::FNetSlotDirtyTrackerImpl::FreeSlotLocked(FSlotEntry& Entry, uint32 SlotIndex)
{
	using namespace Private::NetSlotDirtyTracker;

	const uint64 Meta = Entry.Meta.load(std::memory_order_relaxed);
	const uint32 Generation = FSlotMeta::GetGeneration(Meta);
	const uint32 WordOffset = FSlotMeta::GetWordOffset(Meta);
	const uint32 WordCount = FSlotMeta::GetWordCount(Meta);

	// Bumping the generation makes outstanding ids stale before the words are reused. AllocateSlotLocked clears the words.
	Entry.Meta.store(FSlotMeta::Make(Generation >= MaxGeneration ? 1U : Generation + 1U, 0U, 0U, false), std::memory_order_release);
	if (WordCount > InlineMaskWordCount)
	{
		const uint32 ExternalWordCount = WordCount - InlineMaskWordCount;
		if (FSlotMeta::IsAllocatedBlock(Meta))
		{
			FreeMaskBlockIndices.FindOrAdd(ExternalWordCount).Add(WordOffset);
		}
		else
		{
			FreeMaskWordOffsets[ExternalWordCount].Add(WordOffset);
		}
	}

	AllocatedSlots.ClearBit(SlotIndex);
}

bool Private::FNetSlotDirtyTrackerImpl::AllocatePoolMaskWordsLocked(uint32 PoolWordCount, uint32& OutWordOffset)
{
	using namespace Private::NetSlotDirtyTracker;

	TArray<uint32>& FreeOffsets = FreeMaskWordOffsets[PoolWordCount];
	if (!FreeOffsets.IsEmpty())
	{
		OutWordOffset = FreeOffsets.Pop(EAllowShrinking::No);
		return true;
	}

	// A slot's words never span two chunks.
	uint32 WordOffset = NextMaskWordOffset;
	if ((WordOffset & (MaskWordsPerChunk - 1U)) + PoolWordCount > MaskWordsPerChunk)
	{
		WordOffset = Align(WordOffset, MaskWordsPerChunk);
	}

	const uint32 ChunkIndex = WordOffset >> MaskWordsPerChunkLog2;
	if (ChunkIndex >= MaxMaskChunkCount)
	{
		return false;
	}

	if (MaskChunks[ChunkIndex].load(std::memory_order_relaxed) == nullptr)
	{
		MaskChunks[ChunkIndex].store(new std::atomic<uint64>[MaskWordsPerChunk](), std::memory_order_release);
	}

	OutWordOffset = WordOffset;
	NextMaskWordOffset = WordOffset + PoolWordCount;
	return true;
}

bool Private::FNetSlotDirtyTrackerImpl::AllocateMaskBlockLocked(uint32 BlockWordCount, uint32& OutBlockIndex)
{
	using namespace Private::NetSlotDirtyTracker;

	if (TArray<uint32>* FreeIndices = FreeMaskBlockIndices.Find(BlockWordCount); FreeIndices != nullptr && !FreeIndices->IsEmpty())
	{
		OutBlockIndex = FreeIndices->Pop(EAllowShrinking::No);
		return true;
	}

	const uint32 BlockIndex = NextMaskBlockIndex;
	const uint32 ChunkIndex = BlockIndex >> MaskBlocksPerChunkLog2;
	if (ChunkIndex >= MaxMaskBlockChunkCount)
	{
		return false;
	}

	FMaskBlockChunk* Chunk = MaskBlockChunks[ChunkIndex].load(std::memory_order_relaxed);
	if (Chunk == nullptr)
	{
		Chunk = new FMaskBlockChunk();
		MaskBlockChunks[ChunkIndex].store(Chunk, std::memory_order_release);
	}

	Chunk->Blocks[BlockIndex & (MaskBlocksPerChunk - 1U)].store(new std::atomic<uint64>[BlockWordCount](), std::memory_order_release);
	OutBlockIndex = BlockIndex;
	++NextMaskBlockIndex;
	return true;
}

void Private::FNetSlotDirtyTrackerImpl::HarvestLocked()
{
	using namespace Private::NetSlotDirtyTracker;

	// Dirty slots are prefetched when found and harvested a group of leaf words at a time, which overlaps their cache misses.
	constexpr uint32 MaxPendingSlotCount = 32U;
	FSlotChunk* PendingChunk = nullptr;
	uint32 PendingChunkIndex = 0U;
	uint32 PendingLeafWordIndices[MaxPendingSlotCount] = {};
	uint64 PendingLeafBits[MaxPendingSlotCount] = {};
	uint32 PendingLeafWordCount = 0U;
	uint32 PendingSlotCount = 0U;
	auto HarvestPendingLeafWords = [this, &PendingChunk, &PendingChunkIndex, &PendingLeafWordIndices, &PendingLeafBits, &PendingLeafWordCount, &PendingSlotCount]()
	{
		for (uint32 PendingIt = 0U; PendingIt < PendingLeafWordCount; ++PendingIt)
		{
			HarvestLeafWordLocked(*PendingChunk, PendingChunkIndex, PendingLeafWordIndices[PendingIt], PendingLeafBits[PendingIt]);
		}
		PendingLeafWordCount = 0U;
		PendingSlotCount = 0U;
	};

	for (uint32 ChunkWordIndex = 0U; ChunkWordIndex < ChunkWordCount; ++ChunkWordIndex)
	{
		for (uint64 ChunkBits = DirtyChunkWords[ChunkWordIndex].exchange(0U, std::memory_order_acq_rel); ChunkBits != 0U; ChunkBits &= ChunkBits - 1U)
		{
			const uint32 ChunkIndex = ChunkWordIndex * 64U + GetLowestSetBitIndex(ChunkBits);
			FSlotChunk& Chunk = *SlotChunks[ChunkIndex].load(std::memory_order_relaxed);
			HarvestPendingLeafWords();
			PendingChunk = &Chunk;
			PendingChunkIndex = ChunkIndex;
			for (uint32 SummaryWordIndex = 0U; SummaryWordIndex < SummaryWordsPerChunk; ++SummaryWordIndex)
			{
				for (uint64 SummaryBits = Chunk.DirtySummaryWords[SummaryWordIndex].exchange(0U, std::memory_order_acq_rel); SummaryBits != 0U; SummaryBits &= SummaryBits - 1U)
				{
					const uint32 LeafWordIndex = SummaryWordIndex * 64U + GetLowestSetBitIndex(SummaryBits);
					const uint64 LeafBits = Chunk.DirtyLeafWords[LeafWordIndex].exchange(0U, std::memory_order_acq_rel);
					if (LeafBits == 0U)
					{
						continue;
					}

					for (uint64 PrefetchBits = LeafBits; PrefetchBits != 0U; PrefetchBits &= PrefetchBits - 1U)
					{
						FPlatformMisc::Prefetch(&Chunk.Entries[LeafWordIndex * 64U + GetLowestSetBitIndex(PrefetchBits)]);
					}

					PendingLeafWordIndices[PendingLeafWordCount] = LeafWordIndex;
					PendingLeafBits[PendingLeafWordCount] = LeafBits;
					++PendingLeafWordCount;
					PendingSlotCount += static_cast<uint32>(FPlatformMath::CountBits64(LeafBits));
					if (PendingSlotCount >= MaxPendingSlotCount)
					{
						HarvestPendingLeafWords();
					}
				}
			}
		}
	}

	HarvestPendingLeafWords();
}

void Private::FNetSlotDirtyTrackerImpl::HarvestLeafWordLocked(FSlotChunk& Chunk, uint32 ChunkIndex, uint32 LeafWordIndex, uint64 LeafBits)
{
	using namespace Private::NetSlotDirtyTracker;

	// The words of all dirty slots of the leaf word are taken first, so that each subscription is tested once per 64 slots.
	HarvestedEntries.Reset();
	HarvestedWords.Reset();
	uint16 FirstHarvestedEntries[64];
	uint16 EndHarvestedEntries[64];
	uint64 HarvestedSlotBits = 0U;
	for (uint64 SlotBits = LeafBits; SlotBits != 0U; SlotBits &= SlotBits - 1U)
	{
		const uint32 SlotBit = GetLowestSetBitIndex(SlotBits);
		const uint32 LocalIndex = LeafWordIndex * 64U + SlotBit;
		FSlotEntry& Entry = Chunk.Entries[LocalIndex];
		const uint64 Meta = Entry.Meta.load(std::memory_order_relaxed);
		const uint32 WordCount = FSlotMeta::GetWordCount(Meta);
		const FNetSlotId SlotId((ChunkIndex << SlotsPerChunkLog2) | LocalIndex, FSlotMeta::GetGeneration(Meta));

		FirstHarvestedEntries[SlotBit] = static_cast<uint16>(HarvestedEntries.Num());
		for (uint32 MaskWordBase = 0U; MaskWordBase < WordCount; MaskWordBase += BatchEntryMaxWordCount)
		{
			const uint32 FirstWord = static_cast<uint32>(HarvestedWords.Num());
			uint64 WordMask = 0U;
			const uint32 EntryWordCount = FMath::Min(WordCount - MaskWordBase, BatchEntryMaxWordCount);
			for (uint32 WordIt = 0U; WordIt < EntryWordCount; ++WordIt)
			{
				// Clean words are exchanged too, so that a mark setting a bit after the exchange sees the cleared leaf bit and marks the slot again.
				if (const uint64 Word = GetMaskWord(Entry, Meta, MaskWordBase + WordIt).exchange(0U, std::memory_order_acq_rel))
				{
					HarvestedWords.Add(Word);
					WordMask |= 1ULL << WordIt;
				}
			}

			if (WordMask != 0U)
			{
				HarvestedEntries.Add({SlotId, WordMask, FirstWord, MaskWordBase});
			}
		}
		EndHarvestedEntries[SlotBit] = static_cast<uint16>(HarvestedEntries.Num());

		if (EndHarvestedEntries[SlotBit] != FirstHarvestedEntries[SlotBit])
		{
			HarvestedSlotBits |= 1ULL << SlotBit;
		}
	}

	if (HarvestedSlotBits == 0U)
	{
		return;
	}

	for (const FChunkSubscription& Subscription : Chunk.Subscriptions)
	{
		for (uint64 SlotBits = Subscription.SlotWords[LeafWordIndex] & HarvestedSlotBits; SlotBits != 0U; SlotBits &= SlotBits - 1U)
		{
			const uint32 SlotBit = GetLowestSetBitIndex(SlotBits);
			for (uint32 EntryIt = FirstHarvestedEntries[SlotBit]; EntryIt < EndHarvestedEntries[SlotBit]; ++EntryIt)
			{
				const FNetSlotDirtyBatch::FEntry& Entry = HarvestedEntries[EntryIt];
				DeliverLocked(Subscription.SubscriberId, Entry.SlotId, Entry.MaskWordBase, Entry.WordMask, MakeConstArrayView(HarvestedWords.GetData() + Entry.FirstWordIndex, FPlatformMath::CountBits64(Entry.WordMask)));
			}
		}
	}
}

void FNetSlotDirtyTracker::Init()
{
	checkf(Instance == nullptr, TEXT("Only one FNetSlotDirtyTracker instance may exist."));
	Instance = new Private::FNetSlotDirtyTrackerImpl();
	SetEnabled(Private::NetSlotDirtyTracker::bUseSlotDirtyTracker);
	bIsMultiOwnerPushModelEnabled.store(Private::NetSlotDirtyTracker::bUseSlotDirtyTracker && Private::NetSlotDirtyTracker::bUseMultiOwnerPushModel, std::memory_order_relaxed);
}

void FNetSlotDirtyTracker::Deinit()
{
	delete Instance;
	Instance = nullptr;
	State.store(0U, std::memory_order_relaxed);
	bIsMultiOwnerPushModelEnabled.store(false, std::memory_order_relaxed);
}

void FNetSlotDirtyTracker::SetEnabled(bool bEnabled)
{
	if (bEnabled)
	{
		State.fetch_or(EnabledFlag, std::memory_order_relaxed);
	}
	else
	{
		State.fetch_and(~EnabledFlag, std::memory_order_relaxed);
	}
}

void FNetSlotDirtyTracker::SetReadOnly(bool bReadOnly)
{
	if (bReadOnly)
	{
		State.fetch_or(ReadOnlyFlag, std::memory_order_relaxed);
	}
	else
	{
		State.fetch_and(~ReadOnlyFlag, std::memory_order_relaxed);
	}
}

void FNetSlotDirtyTracker::MarkDirty(FNetSlotId SlotId, uint32 Bit)
{
	if (Private::FNetSlotDirtyTrackerImpl* Tracker = Instance)
	{
		Tracker->MarkBit(SlotId, Bit);
	}
}

void FNetSlotDirtyTracker::MarkDirtyRange(FNetSlotId SlotId, uint32 FirstBit, uint32 LastBit)
{
	if (Private::FNetSlotDirtyTrackerImpl* Tracker = Instance)
	{
		Tracker->Mark(SlotId, FirstBit, LastBit);
	}
}

static_assert((~0ULL >> FNetSlotId::GenerationShift) > Private::NetSlotDirtyTracker::MaxGeneration, "The invalid push id must decode to a generation no slot has, so push id marks need no check for it.");

void PushModelDirtySlot::MarkDirty(uint64 PushId, uint32 RepIndex)
{
	FNetSlotDirtyTracker::MarkDirty(FNetSlotId(PushId & ~FirstBitMask), GetFirstBit(PushId) + RepIndex);
}

void PushModelDirtySlot::MarkDirtyRange(uint64 PushId, uint32 FirstRepIndex, uint32 LastRepIndex)
{
	const uint32 FirstBit = GetFirstBit(PushId);
	FNetSlotDirtyTracker::MarkDirtyRange(FNetSlotId(PushId & ~FirstBitMask), FirstBit + FirstRepIndex, FirstBit + LastRepIndex);
}

FNetSlotDirtyTracker::FSubscriberId FNetSlotDirtyTracker::RegisterSubscriber(INetSlotDirtySubscriber* Subscriber)
{
	Private::FNetSlotDirtyTrackerImpl* Tracker = Instance;
	return (Tracker != nullptr && Subscriber != nullptr) ? Tracker->RegisterSubscriber(Subscriber) : InvalidSubscriberId;
}

void FNetSlotDirtyTracker::UnregisterSubscriber(FSubscriberId SubscriberId)
{
	if (Private::FNetSlotDirtyTrackerImpl* Tracker = Instance)
	{
		Tracker->UnregisterSubscriber(SubscriberId);
	}
}

void FNetSlotDirtyTracker::AddUser()
{
	if (Private::FNetSlotDirtyTrackerImpl* Tracker = Instance)
	{
		Tracker->AddUser();
	}
}

void FNetSlotDirtyTracker::RemoveUser()
{
	if (Private::FNetSlotDirtyTrackerImpl* Tracker = Instance)
	{
		Tracker->RemoveUser();
	}
}

FNetSlotId FNetSlotDirtyTracker::Subscribe(FSubscriberId SubscriberId, FNetSlotId ExistingSlotId, uint32 BitCount)
{
	Private::FNetSlotDirtyTrackerImpl* Tracker = Instance;
	if (Tracker == nullptr)
	{
		return FNetSlotId();
	}

	const Private::NetSlotDirtyTracker::FSubscribeResult Result = Tracker->Subscribe(SubscriberId, ExistingSlotId, BitCount);
	const FNetSlotId SlotId = Result.SlotId;
	if (Result.bAddedSubscription)
	{
		// Subscribers with a pending unsubscribe still count, so this only releases a slot nobody else holds.
		AutoRTFM::OnAbort([Tracker, SubscriberId, SlotId]()
		{
			Tracker->Unsubscribe(SubscriberId, SlotId);
		});
	}
	else if (Result.bCancelledPendingUnsubscribe)
	{
		// Restores the cancelled pending unsubscribe.
		AutoRTFM::OnAbort([Tracker, SubscriberId, SlotId]()
		{
			Tracker->BeginPendingUnsubscribe(SubscriberId, SlotId);
		});
	}

	return SlotId;
}

bool FNetSlotDirtyTracker::Unsubscribe(FSubscriberId SubscriberId, FNetSlotId SlotId)
{
	Private::FNetSlotDirtyTrackerImpl* Tracker = Instance;
	if (Tracker == nullptr)
	{
		return false;
	}

	// The subscriber keeps receiving marks until the transaction commits, so an abort loses none of them.
	if (AutoRTFM::IsClosed())
	{
		using Private::NetSlotDirtyTracker::EPendingUnsubscribe;

		const EPendingUnsubscribe PendingUnsubscribe = Tracker->BeginPendingUnsubscribe(SubscriberId, SlotId);
		if (PendingUnsubscribe != EPendingUnsubscribe::NotSubscribed)
		{
			AutoRTFM::OnAbort([Tracker, SubscriberId, SlotId]()
			{
				Tracker->CancelPendingUnsubscribe(SubscriberId, SlotId);
			});
			AutoRTFM::OnCommit([Tracker, SubscriberId, SlotId]()
			{
				Tracker->CompletePendingUnsubscribe(SubscriberId, SlotId);
			});
		}
		return PendingUnsubscribe == EPendingUnsubscribe::ReleasesSlot;
	}

	return Tracker->Unsubscribe(SubscriberId, SlotId);
}

void FNetSlotDirtyTracker::Collect(FSubscriberId SubscriberId)
{
	Private::FNetSlotDirtyTrackerImpl* Tracker = Instance;
	if (Tracker == nullptr)
	{
		return;
	}

	INetSlotDirtySubscriber* Callback = nullptr;
	const FNetSlotDirtyBatch* Batch = Tracker->BeginCollect(SubscriberId, Callback);
	if (Batch == nullptr)
	{
		return;
	}

	// Harvested entries are taken out of the tracker in the open, so an abort must hand them back.
	AutoRTFM::OnAbort([Tracker, SubscriberId]()
	{
		Tracker->ReturnInFlight(SubscriberId);
	});

	if (!Batch->IsEmpty())
	{
		Callback->ApplyDirtySlots(*Batch);
	}

	AutoRTFM::OnCommit([Tracker, SubscriberId]()
	{
		Tracker->ReleaseInFlight(SubscriberId);
	});
}

void FNetSlotDirtyTracker::EndCollect(FSubscriberId SubscriberId)
{
	Private::FNetSlotDirtyTrackerImpl* Tracker = Instance;
	if (Tracker == nullptr)
	{
		return;
	}

	// Other collects may only apply entries once nothing a rollback could restore remains in the subscriber's state.
	AutoRTFM::OnAbort([Tracker, SubscriberId]()
	{
		Tracker->SetIdle(SubscriberId);
	});
	AutoRTFM::OnCommit([Tracker, SubscriberId]()
	{
		Tracker->SetIdle(SubscriberId);
	});
}

bool FNetSlotDirtyTracker::IsLiveSlot(FNetSlotId SlotId)
{
	const Private::FNetSlotDirtyTrackerImpl* Tracker = Instance;
	return Tracker != nullptr && Tracker->FindLiveSlot(SlotId) != nullptr;
}

}
