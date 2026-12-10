// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Algo/RandomShuffle.h"
#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Thread.h"
#include "Math/RandomStream.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CommandLine.h"
#include "Misc/Optional.h"
#include "Misc/Parse.h"
#include "Net/Core/DirtyNetObjectTracker/GlobalDirtyNetObjectTracker.h"
#include "Net/Core/DirtyNetObjectTracker/NetSlotDirtyTracker.h"
#include "Net/Core/NetHandle/NetHandleManager.h"
#include "Tasks/Task.h"
#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "Templates/AlignmentTemplates.h"
#include "Templates/Function.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogNetSlotDirtyTrackerTest, Log, All);

namespace UE::Net::Private
{

class FTestSlotDirtySubscriber : public INetSlotDirtySubscriber
{
public:
	virtual void ApplyDirtySlots(const FNetSlotDirtyBatch& Batch) override
	{
		++ApplyCount;
		for (const FNetSlotDirtyBatch::FEntry& Entry : Batch.GetEntries())
		{
			TSet<uint32>& Bits = DirtyBits.FindOrAdd(Entry.SlotId);
			Batch.ForAllSetBits(Entry, [&Bits](uint32 Bit)
			{
				Bits.Add(Bit);
			});

			if (OnSlotApplied)
			{
				OnSlotApplied(Entry.SlotId);
			}
		}
	}

	bool IsBitDirty(FNetSlotId SlotId, uint32 Bit) const
	{
		const TSet<uint32>* Bits = DirtyBits.Find(SlotId);
		return Bits != nullptr && Bits->Contains(Bit);
	}

	uint32 GetDirtyBitCount(FNetSlotId SlotId) const
	{
		const TSet<uint32>* Bits = DirtyBits.Find(SlotId);
		return Bits != nullptr ? static_cast<uint32>(Bits->Num()) : 0U;
	}

	void Collect()
	{
		FNetSlotDirtyTracker::Collect(Id);
		FNetSlotDirtyTracker::EndCollect(Id);
	}

	FNetSlotId Subscribe(FNetSlotId ExistingSlotId = FNetSlotId())
	{
		return FNetSlotDirtyTracker::Subscribe(Id, ExistingSlotId, DefaultBitCount);
	}

	bool Unsubscribe(FNetSlotId SlotId)
	{
		return FNetSlotDirtyTracker::Unsubscribe(Id, SlotId);
	}

	void Reset()
	{
		DirtyBits.Reset();
		ApplyCount = 0U;
	}

	TMap<FNetSlotId, TSet<uint32>> DirtyBits;
	/** Called for each applied slot, where Iris would poll the object's state. */
	TFunction<void(FNetSlotId)> OnSlotApplied;
	FNetSlotDirtyTracker::FSubscriberId Id = FNetSlotDirtyTracker::InvalidSubscriberId;
	uint32 ApplyCount = 0U;

private:
	static constexpr uint32 DefaultBitCount = 70U;
};

class FNetSlotDirtyTrackerTestFixture : public FNetworkAutomationTestSuiteFixture
{
protected:
	virtual void TearDown() override
	{
		for (const TUniquePtr<FTestSlotDirtySubscriber>& Subscriber : Subscribers)
		{
			FNetSlotDirtyTracker::UnregisterSubscriber(Subscriber->Id);
		}
		Subscribers.Reset();

		FNetworkAutomationTestSuiteFixture::TearDown();
	}

	template<typename SubscriberType = FTestSlotDirtySubscriber>
	SubscriberType& AddSubscriber()
	{
		TUniquePtr<SubscriberType> NewSubscriber = MakeUnique<SubscriberType>();
		SubscriberType& Subscriber = *NewSubscriber;
		Subscribers.Add(MoveTemp(NewSubscriber));
		Subscriber.Id = FNetSlotDirtyTracker::RegisterSubscriber(&Subscriber);
		return Subscriber;
	}

	/** Unregisters before teardown and forgets the id, which a later registration may reuse. */
	void UnregisterSubscriber(FTestSlotDirtySubscriber& Subscriber)
	{
		FNetSlotDirtyTracker::UnregisterSubscriber(Subscriber.Id);
		Subscriber.Id = FNetSlotDirtyTracker::InvalidSubscriberId;
	}

	TArray<TUniquePtr<FTestSlotDirtySubscriber>> Subscribers;
};

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, CollectDeliversMarkedBits)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	UE_NET_ASSERT_NE(Subscriber.Id, FNetSlotDirtyTracker::InvalidSubscriberId);

	const FNetSlotId SlotId = Subscriber.Subscribe();
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));

	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.ApplyCount, 0U);

	FNetSlotDirtyTracker::MarkDirty(SlotId, 3U);
	FNetSlotDirtyTracker::MarkDirty(SlotId, 66U);
	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.ApplyCount, 1U);
	UE_NET_ASSERT_EQ(Subscriber.GetDirtyBitCount(SlotId), 2U);
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, 3U));
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, 66U));

	Subscriber.Reset();
	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.ApplyCount, 0U);
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, RepeatedMarksAreDeliveredOnce)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	const FNetSlotId SlotId = Subscriber.Subscribe();

	for (uint32 It = 0U; It < 8U; ++It)
	{
		FNetSlotDirtyTracker::MarkDirty(SlotId, 5U);
	}
	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.ApplyCount, 1U);
	UE_NET_ASSERT_EQ(Subscriber.GetDirtyBitCount(SlotId), 1U);
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, 5U));

	// The bit can be marked again once collected.
	Subscriber.Reset();
	FNetSlotDirtyTracker::MarkDirty(SlotId, 5U);
	Subscriber.Collect();
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, 5U));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, RangeMarksAndBitsOutsideTheSlot)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	const FNetSlotId SlotId = Subscriber.Subscribe();
	constexpr uint32 SlotBitCount = 128U;

	FNetSlotDirtyTracker::MarkDirtyRange(SlotId, 60U, 67U);
	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.GetDirtyBitCount(SlotId), 8U);
	for (uint32 Bit = 60U; Bit <= 67U; ++Bit)
	{
		UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, Bit));
	}

	Subscriber.Reset();
	FNetSlotDirtyTracker::MarkDirty(SlotId, SlotBitCount);
	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.ApplyCount, 0U);

	FNetSlotDirtyTracker::MarkDirtyRange(SlotId, SlotBitCount - 1U, ~0U);
	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.GetDirtyBitCount(SlotId), 1U);
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, SlotBitCount - 1U));

	// Ranges from the inline words into the pool, across the 64-word entries of a large slot, and an empty range.
	const FNetSlotId PooledSlotId = FNetSlotDirtyTracker::Subscribe(Subscriber.Id, FNetSlotId(), 5U * 64U);
	const FNetSlotId LargeSlotId = FNetSlotDirtyTracker::Subscribe(Subscriber.Id, FNetSlotId(), FNetSlotDirtyTracker::MaxBitCount);
	FNetSlotDirtyTracker::MarkDirtyRange(PooledSlotId, 150U, 300U);
	FNetSlotDirtyTracker::MarkDirtyRange(LargeSlotId, 4000U, 4200U);
	FNetSlotDirtyTracker::MarkDirtyRange(LargeSlotId, 10U, 9U);
	Subscriber.Reset();
	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.GetDirtyBitCount(PooledSlotId), 151U);
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(PooledSlotId, 150U));
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(PooledSlotId, 300U));
	UE_NET_ASSERT_EQ(Subscriber.GetDirtyBitCount(LargeSlotId), 201U);
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(LargeSlotId, 4095U));
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(LargeSlotId, 4096U));
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(LargeSlotId, 4200U));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, SlotIdAndPushIdLayout)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	const FNetSlotId SlotId = Subscriber.Subscribe();
	UE_NET_ASSERT_EQ(SlotId.GetValue() >> FNetSlotId::MaxValueBits, 0ULL);
	const uint64 SlotIdFirstBitField = SlotId.GetValue() & PushModelDirtySlot::FirstBitMask;
	UE_NET_ASSERT_EQ(SlotIdFirstBitField, 0ULL);
	UE_NET_ASSERT_EQ(FNetSlotId(SlotId.GetIndex(), SlotId.GetGeneration()).GetValue(), SlotId.GetValue());

	constexpr uint32 FirstBit = FNetSlotDirtyTracker::MaxBitCount - 1U;
	const uint64 PushId = PushModelDirtySlot::MakePushId(SlotId, FirstBit);
	UE_NET_ASSERT_EQ(PushModelDirtySlot::GetSlotId(PushId).GetValue(), SlotId.GetValue());
	UE_NET_ASSERT_EQ(PushModelDirtySlot::GetFirstBit(PushId), FirstBit);
	UE_NET_ASSERT_EQ(PushId >> FNetSlotId::MaxValueBits, 0ULL);

	UE_NET_ASSERT_FALSE(PushModelDirtySlot::GetSlotId(FNetSlotId().GetValue()).IsValid());
	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(FNetSlotId()));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, PushIdMarksAreOffsetByFirstBit)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	constexpr uint32 SlotBitCount = 5U * 64U;
	const FNetSlotId SlotId = FNetSlotDirtyTracker::Subscribe(Subscriber.Id, FNetSlotId(), SlotBitCount);
	constexpr uint32 FirstBit = 70U;
	const uint64 PushId = PushModelDirtySlot::MakePushId(SlotId, FirstBit);

	// One inline word and one pool word.
	PushModelDirtySlot::MarkDirty(PushId, 3U);
	PushModelDirtySlot::MarkDirtyRange(PushId, 200U, 210U);
	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.GetDirtyBitCount(SlotId), 12U);
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, FirstBit + 3U));
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, FirstBit + 200U));
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, FirstBit + 210U));

	Subscriber.Reset();
	PushModelDirtySlot::MarkDirty(PushId, SlotBitCount - FirstBit);
	PushModelDirtySlot::MarkDirty(FNetSlotId().GetValue(), 0U);
	PushModelDirtySlot::MarkDirtyRange(FNetSlotId().GetValue(), 0U, 10U);
	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.ApplyCount, 0U);

	// The released slot's index is reused with a new generation.
	UE_NET_ASSERT_TRUE(Subscriber.Unsubscribe(SlotId));
	const FNetSlotId ReusedSlotId = FNetSlotDirtyTracker::Subscribe(Subscriber.Id, FNetSlotId(), SlotBitCount);
	UE_NET_ASSERT_EQ(ReusedSlotId.GetIndex(), SlotId.GetIndex());
	PushModelDirtySlot::MarkDirty(PushId, 3U);
	PushModelDirtySlot::MarkDirtyRange(PushId, 200U, 210U);
	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.ApplyCount, 0U);
}

// Masks above net.Iris.SlotDirtyTracker.MaxPooledMaskWords are allocated separately, and masks above 64 words are delivered as several entries.
UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, LargeSlotsAreAllocatedAndDeliveredInWindows)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	TGuardConsoleVariable<int32> MaxPooledMaskWordsOverride(TEXT("net.Iris.SlotDirtyTracker.MaxPooledMaskWords"), 16);

	constexpr uint32 BitCounts[] = {16U * 64U, 16U * 64U + 1U, 2000U, 5000U, FNetSlotDirtyTracker::MaxBitCount};
	for (const uint32 BitCount : BitCounts)
	{
		const FNetSlotId SlotId = FNetSlotDirtyTracker::Subscribe(Subscriber.Id, FNetSlotId(), BitCount);
		UE_NET_ASSERT_TRUE(SlotId.IsValid());

		const uint32 MarkedBits[] = {0U, 63U, 64U * 3U, BitCount / 2U, BitCount - 1U};
		for (const uint32 Bit : MarkedBits)
		{
			FNetSlotDirtyTracker::MarkDirty(SlotId, Bit);
		}
		FNetSlotDirtyTracker::MarkDirty(SlotId, Align(BitCount, 64U));
		Subscriber.Collect();
		for (const uint32 Bit : MarkedBits)
		{
			UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, Bit));
		}
		UE_NET_ASSERT_EQ(Subscriber.GetDirtyBitCount(SlotId), static_cast<uint32>(TSet<uint32>(MakeArrayView(MarkedBits)).Num()));

		// Bits left in the words of a released slot don't reach the slot that reuses them.
		FNetSlotDirtyTracker::MarkDirty(SlotId, 64U * 3U);
		FNetSlotDirtyTracker::MarkDirty(SlotId, BitCount - 1U);
		UE_NET_ASSERT_TRUE(Subscriber.Unsubscribe(SlotId));
		const FNetSlotId ReusedSlotId = FNetSlotDirtyTracker::Subscribe(Subscriber.Id, FNetSlotId(), BitCount);
		FNetSlotDirtyTracker::MarkDirty(ReusedSlotId, 1U);
		Subscriber.Collect();
		UE_NET_ASSERT_EQ(Subscriber.GetDirtyBitCount(ReusedSlotId), 1U);
		UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(ReusedSlotId, 1U));
		UE_NET_ASSERT_TRUE(Subscriber.Unsubscribe(ReusedSlotId));
	}
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, ChangingMaxPooledMaskWordsKeepsLiveSlots)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	constexpr uint32 BitCount = 20U * 64U;

	TGuardConsoleVariable<int32> PooledMaskWordsOverride(TEXT("net.Iris.SlotDirtyTracker.MaxPooledMaskWords"), 32);
	const FNetSlotId PooledSlotId = FNetSlotDirtyTracker::Subscribe(Subscriber.Id, FNetSlotId(), BitCount);
	TGuardConsoleVariable<int32> AllocatedMaskWordsOverride(TEXT("net.Iris.SlotDirtyTracker.MaxPooledMaskWords"), 8);
	const FNetSlotId AllocatedSlotId = FNetSlotDirtyTracker::Subscribe(Subscriber.Id, FNetSlotId(), BitCount);

	FNetSlotDirtyTracker::MarkDirty(PooledSlotId, BitCount - 1U);
	FNetSlotDirtyTracker::MarkDirty(AllocatedSlotId, BitCount - 2U);
	Subscriber.Collect();
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(PooledSlotId, BitCount - 1U));
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(AllocatedSlotId, BitCount - 2U));
	UE_NET_ASSERT_EQ(Subscriber.GetDirtyBitCount(PooledSlotId), 1U);
	UE_NET_ASSERT_EQ(Subscriber.GetDirtyBitCount(AllocatedSlotId), 1U);

	UE_NET_ASSERT_TRUE(Subscriber.Unsubscribe(PooledSlotId));
	UE_NET_ASSERT_TRUE(Subscriber.Unsubscribe(AllocatedSlotId));

	// Released storage goes back to the kind it came from. Below the inline word count every mask with more words gets a block, above the limit masks of up to 64 words are pooled.
	struct FSlotSize
	{
		int32 MaxPooledMaskWords;
		uint32 BitCount;
	};
	constexpr FSlotSize SlotSizes[] = {{8, BitCount}, {8, BitCount}, {32, BitCount}, {32, BitCount}, {0, 4U * 64U}, {1000, 64U * 64U}, {1000, 65U * 64U}};
	TArray<FNetSlotId> SlotIds;
	for (const FSlotSize& SlotSize : SlotSizes)
	{
		TGuardConsoleVariable<int32> MaxPooledMaskWordsOverride(TEXT("net.Iris.SlotDirtyTracker.MaxPooledMaskWords"), SlotSize.MaxPooledMaskWords);
		SlotIds.Add(FNetSlotDirtyTracker::Subscribe(Subscriber.Id, FNetSlotId(), SlotSize.BitCount));
		FNetSlotDirtyTracker::MarkDirty(SlotIds.Last(), SlotSize.BitCount - static_cast<uint32>(SlotIds.Num()));
	}

	Subscriber.Reset();
	Subscriber.Collect();
	for (int32 SlotIt = 0; SlotIt < SlotIds.Num(); ++SlotIt)
	{
		UE_NET_ASSERT_EQ(Subscriber.GetDirtyBitCount(SlotIds[SlotIt]), 1U);
		UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotIds[SlotIt], SlotSizes[SlotIt].BitCount - static_cast<uint32>(SlotIt + 1)));
		UE_NET_ASSERT_TRUE(Subscriber.Unsubscribe(SlotIds[SlotIt]));
	}
}

// Enough large slots to fill more than one chunk of allocated blocks, and more than one chunk of pool words.
UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, LargeSlotsSpanStorageChunks)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	constexpr int32 SlotCount = 1100;

	struct FStorage
	{
		int32 MaxPooledMaskWords;
		uint32 BitCount;
	};
	constexpr FStorage Storages[] = {{16, 17U * 64U}, {64, 64U * 64U}};
	for (const FStorage& Storage : Storages)
	{
		TGuardConsoleVariable<int32> MaxPooledMaskWordsOverride(TEXT("net.Iris.SlotDirtyTracker.MaxPooledMaskWords"), Storage.MaxPooledMaskWords);
		TArray<FNetSlotId> SlotIds;
		for (int32 SlotIt = 0; SlotIt < SlotCount; ++SlotIt)
		{
			SlotIds.Add(FNetSlotDirtyTracker::Subscribe(Subscriber.Id, FNetSlotId(), Storage.BitCount));
			FNetSlotDirtyTracker::MarkDirty(SlotIds.Last(), Storage.BitCount - 1U - static_cast<uint32>(SlotIt % 64));
		}

		Subscriber.Reset();
		Subscriber.Collect();
		bool bEachSlotGotItsBit = true;
		for (int32 SlotIt = 0; SlotIt < SlotCount; ++SlotIt)
		{
			bEachSlotGotItsBit &= Subscriber.GetDirtyBitCount(SlotIds[SlotIt]) == 1U && Subscriber.IsBitDirty(SlotIds[SlotIt], Storage.BitCount - 1U - static_cast<uint32>(SlotIt % 64));
		}
		UE_NET_ASSERT_TRUE(bEachSlotGotItsBit);

		for (const FNetSlotId SlotId : SlotIds)
		{
			Subscriber.Unsubscribe(SlotId);
		}
	}
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, ReleasedSlotIdsAreIgnored)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	const FNetSlotId SlotId = Subscriber.Subscribe();

	FNetSlotDirtyTracker::MarkDirty(SlotId, 2U);
	UE_NET_ASSERT_TRUE(Subscriber.Unsubscribe(SlotId));
	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));

	FNetSlotDirtyTracker::MarkDirty(SlotId, 4U);
	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.ApplyCount, 0U);

	// The index is reused with a new generation, so marks with the old id are still ignored.
	const FNetSlotId NewSlotId = Subscriber.Subscribe(SlotId);
	UE_NET_ASSERT_EQ(NewSlotId.GetIndex(), SlotId.GetIndex());
	UE_NET_ASSERT_NE(NewSlotId.GetValue(), SlotId.GetValue());

	FNetSlotDirtyTracker::MarkDirty(SlotId, 4U);
	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.ApplyCount, 0U);

	FNetSlotDirtyTracker::MarkDirty(NewSlotId, 4U);
	Subscriber.Collect();
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(NewSlotId, 4U));
	UE_NET_ASSERT_FALSE(Subscriber.IsBitDirty(NewSlotId, 2U));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, SubscribersShareSlot)
{
	FTestSlotDirtySubscriber& SubscriberA = AddSubscriber();
	FTestSlotDirtySubscriber& SubscriberB = AddSubscriber();

	const FNetSlotId SlotId = SubscriberA.Subscribe();
	UE_NET_ASSERT_EQ(SubscriberB.Subscribe(SlotId).GetValue(), SlotId.GetValue());

	UE_NET_ASSERT_FALSE(SubscriberA.Unsubscribe(SlotId));
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));

	FNetSlotDirtyTracker::MarkDirty(SlotId, 8U);
	SubscriberA.Collect();
	SubscriberB.Collect();
	UE_NET_ASSERT_EQ(SubscriberA.ApplyCount, 0U);
	UE_NET_ASSERT_TRUE(SubscriberB.IsBitDirty(SlotId, 8U));

	UE_NET_ASSERT_TRUE(SubscriberB.Unsubscribe(SlotId));
	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));
}

// Some subscribers of a shared slot leave while the others keep receiving its marks.
UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, ManySubscribersShareSlot)
{
	constexpr int32 SubscriberCount = 20;
	TArray<FTestSlotDirtySubscriber*> SlotSubscribers;
	for (int32 SubscriberIt = 0; SubscriberIt < SubscriberCount; ++SubscriberIt)
	{
		SlotSubscribers.Add(&AddSubscriber());
	}

	const FNetSlotId SlotId = SlotSubscribers[0]->Subscribe();
	for (FTestSlotDirtySubscriber* Subscriber : SlotSubscribers)
	{
		UE_NET_ASSERT_EQ(Subscriber->Subscribe(SlotId).GetValue(), SlotId.GetValue());
	}

	FNetSlotDirtyTracker::MarkDirty(SlotId, 9U);
	for (FTestSlotDirtySubscriber* Subscriber : SlotSubscribers)
	{
		Subscriber->Collect();
		UE_NET_ASSERT_TRUE(Subscriber->IsBitDirty(SlotId, 9U));
		Subscriber->Reset();
	}

	constexpr int32 UnsubscribedIndices[] = {0, 3, 10, 19};
	for (const int32 SubscriberIndex : UnsubscribedIndices)
	{
		UE_NET_ASSERT_FALSE(SlotSubscribers[SubscriberIndex]->Unsubscribe(SlotId));
	}

	FNetSlotDirtyTracker::MarkDirty(SlotId, 10U);
	for (int32 SubscriberIndex = 0; SubscriberIndex < SubscriberCount; ++SubscriberIndex)
	{
		FTestSlotDirtySubscriber* Subscriber = SlotSubscribers[SubscriberIndex];
		Subscriber->Collect();
		const bool bIsSubscribed = !MakeArrayView(UnsubscribedIndices).Contains(SubscriberIndex);
		UE_NET_ASSERT_EQ(Subscriber->IsBitDirty(SlotId, 10U), bIsSubscribed);
	}

	constexpr int32 UnregisteredIndex = 1;
	UnregisterSubscriber(*SlotSubscribers[UnregisteredIndex]);
	for (int32 SubscriberIndex = 0; SubscriberIndex < SubscriberCount; ++SubscriberIndex)
	{
		if (SubscriberIndex != UnregisteredIndex && !MakeArrayView(UnsubscribedIndices).Contains(SubscriberIndex))
		{
			UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));
			SlotSubscribers[SubscriberIndex]->Unsubscribe(SlotId);
		}
	}
	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, ManySubscribersCollectOwnSlots)
{
	constexpr int32 SubscriberCount = 100;
	TArray<FTestSlotDirtySubscriber*> SlotSubscribers;
	TArray<FNetSlotId> SlotIds;
	for (int32 SubscriberIt = 0; SubscriberIt < SubscriberCount; ++SubscriberIt)
	{
		FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
		UE_NET_ASSERT_NE(Subscriber.Id, FNetSlotDirtyTracker::InvalidSubscriberId);
		SlotSubscribers.Add(&Subscriber);
		SlotIds.Add(Subscriber.Subscribe());
	}

	for (int32 SubscriberIt = 0; SubscriberIt < SubscriberCount; ++SubscriberIt)
	{
		FNetSlotDirtyTracker::MarkDirty(SlotIds[SubscriberIt], static_cast<uint32>(SubscriberIt % 64));
	}

	for (int32 SubscriberIt = 0; SubscriberIt < SubscriberCount; ++SubscriberIt)
	{
		FTestSlotDirtySubscriber& Subscriber = *SlotSubscribers[SubscriberIt];
		Subscriber.Collect();
		UE_NET_ASSERT_EQ(Subscriber.DirtyBits.Num(), 1);
		UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotIds[SubscriberIt], static_cast<uint32>(SubscriberIt % 64)));
	}
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, SubscribersCollectIndependently)
{
	FTestSlotDirtySubscriber& SubscriberA = AddSubscriber();
	FTestSlotDirtySubscriber& SubscriberB = AddSubscriber();
	const FNetSlotId SlotId = SubscriberA.Subscribe();
	SubscriberB.Subscribe(SlotId);

	FNetSlotDirtyTracker::MarkDirty(SlotId, 10U);
	SubscriberA.Collect();
	UE_NET_ASSERT_TRUE(SubscriberA.IsBitDirty(SlotId, 10U));

	FNetSlotDirtyTracker::MarkDirty(SlotId, 11U);
	SubscriberB.Collect();
	UE_NET_ASSERT_TRUE(SubscriberB.IsBitDirty(SlotId, 10U));
	UE_NET_ASSERT_TRUE(SubscriberB.IsBitDirty(SlotId, 11U));

	SubscriberA.Reset();
	SubscriberA.Collect();
	UE_NET_ASSERT_FALSE(SubscriberA.IsBitDirty(SlotId, 10U));
	UE_NET_ASSERT_TRUE(SubscriberA.IsBitDirty(SlotId, 11U));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, FullInboxOfIdleSubscriberIsApplied)
{
	FTestSlotDirtySubscriber& SubscriberA = AddSubscriber();
	FTestSlotDirtySubscriber& SubscriberB = AddSubscriber();
	const FNetSlotId SlotId = SubscriberA.Subscribe();
	SubscriberB.Subscribe(SlotId);

	TGuardConsoleVariable<int32> MaxInboxBytesOverride(TEXT("net.Iris.SlotDirtyTracker.MaxInboxBytes"), 1);
	FNetSlotDirtyTracker::MarkDirty(SlotId, 12U);
	SubscriberB.Collect();
	UE_NET_ASSERT_EQ(SubscriberA.ApplyCount, 1U);
	UE_NET_ASSERT_TRUE(SubscriberA.IsBitDirty(SlotId, 12U));

	// Nothing is left for the subscriber's own collect.
	SubscriberA.Reset();
	SubscriberA.Collect();
	UE_NET_ASSERT_EQ(SubscriberA.ApplyCount, 0U);
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, InboxOfBusySubscriberIsKept)
{
	FTestSlotDirtySubscriber& SubscriberA = AddSubscriber();
	FTestSlotDirtySubscriber& SubscriberB = AddSubscriber();
	const FNetSlotId SlotId = SubscriberA.Subscribe();
	SubscriberB.Subscribe(SlotId);

	TGuardConsoleVariable<int32> MaxInboxBytesOverride(TEXT("net.Iris.SlotDirtyTracker.MaxInboxBytes"), 1);
	FNetSlotDirtyTracker::Collect(SubscriberA.Id);

	FNetSlotDirtyTracker::MarkDirty(SlotId, 13U);
	SubscriberB.Collect();
	UE_NET_ASSERT_EQ(SubscriberA.ApplyCount, 0U);

	FNetSlotDirtyTracker::EndCollect(SubscriberA.Id);
	FNetSlotDirtyTracker::MarkDirty(SlotId, 14U);
	SubscriberB.Collect();
	UE_NET_ASSERT_EQ(SubscriberA.ApplyCount, 1U);
	UE_NET_ASSERT_TRUE(SubscriberA.IsBitDirty(SlotId, 13U));
	UE_NET_ASSERT_TRUE(SubscriberA.IsBitDirty(SlotId, 14U));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, UnregisterReleasesSlots)
{
	FTestSlotDirtySubscriber& SubscriberA = AddSubscriber();
	FTestSlotDirtySubscriber& SubscriberB = AddSubscriber();
	const FNetSlotId OwnSlotId = SubscriberA.Subscribe();
	const FNetSlotId SharedSlotId = SubscriberA.Subscribe();
	SubscriberB.Subscribe(SharedSlotId);

	UnregisterSubscriber(SubscriberA);
	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(OwnSlotId));
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsLiveSlot(SharedSlotId));

	FNetSlotDirtyTracker::MarkDirty(SharedSlotId, 15U);
	SubscriberB.Collect();
	UE_NET_ASSERT_TRUE(SubscriberB.IsBitDirty(SharedSlotId, 15U));
}

// Enough slots to span several slot chunks, each of which keeps its own subscriptions.
UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, SubscriptionsSpanSlotChunks)
{
	FTestSlotDirtySubscriber& SubscriberA = AddSubscriber();
	FTestSlotDirtySubscriber& SubscriberB = AddSubscriber();

	constexpr int32 SlotCount = 40000;
	TArray<FNetSlotId> SlotIds;
	for (int32 SlotIt = 0; SlotIt < SlotCount; ++SlotIt)
	{
		SlotIds.Add(SubscriberA.Subscribe());
		if (SlotIt % 3 == 0)
		{
			SubscriberB.Subscribe(SlotIds.Last());
		}
	}

	for (int32 SlotIt = 0; SlotIt < SlotCount; SlotIt += 7)
	{
		FNetSlotDirtyTracker::MarkDirty(SlotIds[SlotIt], 1U);
	}
	SubscriberB.Collect();

	bool bOnlySubscribedSlotsDelivered = true;
	for (int32 SlotIt = 0; SlotIt < SlotCount; ++SlotIt)
	{
		bOnlySubscribedSlotsDelivered &= SubscriberB.IsBitDirty(SlotIds[SlotIt], 1U) == (SlotIt % 21 == 0);
	}
	UE_NET_ASSERT_TRUE(bOnlySubscribedSlotsDelivered);

	UnregisterSubscriber(SubscriberA);
	bool bOnlySharedSlotsLive = true;
	for (int32 SlotIt = 0; SlotIt < SlotCount; ++SlotIt)
	{
		bOnlySharedSlotsLive &= FNetSlotDirtyTracker::IsLiveSlot(SlotIds[SlotIt]) == (SlotIt % 3 == 0);
	}
	UE_NET_ASSERT_TRUE(bOnlySharedSlotsLive);

	SubscriberB.Reset();
	FNetSlotDirtyTracker::MarkDirty(SlotIds[SlotCount - 2], 2U);
	FNetSlotDirtyTracker::MarkDirty(SlotIds[3], 2U);
	SubscriberB.Collect();
	UE_NET_ASSERT_EQ(SubscriberB.DirtyBits.Num(), 1);
	UE_NET_ASSERT_TRUE(SubscriberB.IsBitDirty(SlotIds[3], 2U));
}

/** Concurrency tests run much longer with -NetSlotDirtyTrackerStress, for runs on weak memory models or under a thread sanitizer. */
static bool IsStressRun()
{
	return FParse::Param(FCommandLine::Get(), TEXT("NetSlotDirtyTrackerStress"));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, ConcurrentMarksAreNotLost)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	TGuardConsoleVariable<int32> MaxPooledMaskWordsOverride(TEXT("net.Iris.SlotDirtyTracker.MaxPooledMaskWords"), 16);

	constexpr uint32 SlotCount = 512U;
	constexpr uint32 ThreadCount = 8U;
	const uint32 Rounds = IsStressRun() ? 4096U : 64U;

	// Inline and pool words, then inline words and an allocated block.
	for (const uint32 BitCount : {260U, 1100U})
	{
		TArray<FNetSlotId> SlotIds;
		TMap<FNetSlotId, uint32> SlotIndices;
		for (uint32 SlotIt = 0U; SlotIt < SlotCount; ++SlotIt)
		{
			const FNetSlotId SlotId = FNetSlotDirtyTracker::Subscribe(Subscriber.Id, FNetSlotId(), BitCount);
			SlotIds.Add(SlotId);
			SlotIndices.Add(SlotId, SlotIt);
		}

		auto GetMarkedBit = [BitCount](uint32 ThreadIt, uint32 Round)
		{
			return (ThreadIt * 131U + Round * 17U) % BitCount;
		};

		// Each mark follows a write of its slot's state, which the collect delivering the mark must see.
		// Bits are marked repeatedly, so a lost mark shows as a stale state rather than a missing bit.
		std::atomic<uint32> States[SlotCount] = {};
		uint32 ObservedStates[SlotCount] = {};
		Subscriber.Reset();
		Subscriber.OnSlotApplied = [&SlotIndices, &States, &ObservedStates](FNetSlotId SlotId)
		{
			if (const uint32* SlotIt = SlotIndices.Find(SlotId))
			{
				ObservedStates[*SlotIt] = States[*SlotIt].load(std::memory_order_relaxed);
			}
		};

		// Every thread marks every slot, so neighbouring slots and the same mask words are marked concurrently.
		std::atomic<uint32> FinishedThreadCount = 0U;
		TArray<UE::Tasks::FTask> Tasks;
		for (uint32 ThreadIt = 0U; ThreadIt < ThreadCount; ++ThreadIt)
		{
			Tasks.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION, [&SlotIds, &States, &FinishedThreadCount, GetMarkedBit, Rounds, ThreadIt]()
			{
				for (uint32 Round = 0U; Round < Rounds; ++Round)
				{
					for (uint32 SlotIt = 0U; SlotIt < SlotCount; ++SlotIt)
					{
						States[SlotIt].store(Round * ThreadCount + ThreadIt + 1U, std::memory_order_relaxed);
						FNetSlotDirtyTracker::MarkDirty(SlotIds[SlotIt], GetMarkedBit(ThreadIt, Round));
					}
				}
				FinishedThreadCount.fetch_add(1U);
			}));
		}

		// Launched last, so a wait that runs the tasks inline runs the marking tasks first.
		Tasks.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Subscriber, &FinishedThreadCount]()
		{
			while (FinishedThreadCount.load() < ThreadCount)
			{
				Subscriber.Collect();
			}
		}));
		UE::Tasks::Wait(Tasks);
		Subscriber.Collect();
		Subscriber.OnSlotApplied = nullptr;

		bool bAllMarksDelivered = true;
		bool bAllStatesObserved = true;
		for (uint32 SlotIt = 0U; SlotIt < SlotCount; ++SlotIt)
		{
			for (uint32 ThreadIt = 0U; ThreadIt < ThreadCount; ++ThreadIt)
			{
				for (uint32 Round = 0U; Round < Rounds; ++Round)
				{
					bAllMarksDelivered &= Subscriber.IsBitDirty(SlotIds[SlotIt], GetMarkedBit(ThreadIt, Round));
				}
			}
			bAllStatesObserved &= ObservedStates[SlotIt] == States[SlotIt].load(std::memory_order_relaxed);
		}
		UE_NET_ASSERT_TRUE(bAllMarksDelivered);
		UE_NET_ASSERT_TRUE(bAllStatesObserved);
	}
}

/** Records delivered bits and observed states by slot index, so that a collect costs little and many collects run while the marks are made. */
class FFlatTestSlotDirtySubscriber : public FTestSlotDirtySubscriber
{
public:
	virtual void ApplyDirtySlots(const FNetSlotDirtyBatch& Batch) override
	{
		++ApplyCount;
		for (const FNetSlotDirtyBatch::FEntry& Entry : Batch.GetEntries())
		{
			const int32 SlotIndex = static_cast<int32>(Entry.SlotId.GetIndex());
			if (!DeliveredBits.IsValidIndex(SlotIndex))
			{
				continue;
			}

			uint64& Bits = DeliveredBits[SlotIndex];
			Batch.ForAllSetBits(Entry, [&Bits](uint32 Bit)
			{
				Bits |= 1ULL << (Bit & 63U);
			});
			ObservedStates[SlotIndex] = States[SlotIndex].load(std::memory_order_relaxed);
		}
	}

	/** Indexed by tracker slot index. DeliveredBits keeps bits 0 to 63 of each slot. */
	TArray<uint64> DeliveredBits;
	TArray<uint32> ObservedStates;
	const std::atomic<uint32>* States = nullptr;
};

// Sparse marks over several chunks race frequent collects at every level of the dirty bitset, where a mark that sets the first bit of a word also sets the bit one level up.
UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, ConcurrentMarksAcrossChunksAreNotLost)
{
	// The marks wait for a collect thread, which doesn't run without multithreading.
	if (!FPlatformProcess::SupportsMultithreading())
	{
		UE_LOGF(LogNetSlotDirtyTrackerTest, Display, "ConcurrentMarksAcrossChunksAreNotLost is skipped without multithreading.");
		return;
	}

	FFlatTestSlotDirtySubscriber& Subscriber = AddSubscriber<FFlatTestSlotDirtySubscriber>();

	// The tracker's chunks hold 16384 slots and its summary words cover 4096, so this spans four chunks and thirteen summary words.
	constexpr uint32 SlotsPerChunk = 16384U;
	constexpr uint32 SlotCount = 3U * SlotsPerChunk + 1000U;
	constexpr uint32 BitCount = 64U;
	constexpr uint32 ThreadCount = 8U;
	constexpr uint32 Rounds = 16U;
	constexpr uint32 MarksPerRound = 256U;
	constexpr uint32 MarksPerBurst = 16U;
	// Stress runs repeat the test with other slots.
	const uint32 Repetitions = IsStressRun() ? 200U : 1U;

	TArray<FNetSlotId> SlotIds;
	SlotIds.Reserve(SlotCount);
	TSet<uint32> ChunkIndices;
	uint32 SlotIndexCount = 0U;
	bool bAllSubscribed = true;
	for (uint32 SlotIt = 0U; SlotIt < SlotCount; ++SlotIt)
	{
		const FNetSlotId SlotId = FNetSlotDirtyTracker::Subscribe(Subscriber.Id, FNetSlotId(), BitCount);
		bAllSubscribed &= SlotId.IsValid();
		SlotIds.Add(SlotId);
		ChunkIndices.Add(SlotId.GetIndex() / SlotsPerChunk);
		SlotIndexCount = FMath::Max(SlotIndexCount, SlotId.GetIndex() + 1U);
	}
	UE_NET_ASSERT_TRUE(bAllSubscribed);
	UE_NET_ASSERT_GE(ChunkIndices.Num(), 4);

	// As in ConcurrentMarksAreNotLost, the collect that delivers a slot's last mark must see the state written before it.
	TUniquePtr<std::atomic<uint32>[]> States = MakeUnique<std::atomic<uint32>[]>(SlotIndexCount);
	Subscriber.ObservedStates.SetNumZeroed(static_cast<int32>(SlotIndexCount));
	Subscriber.States = States.Get();

	auto GetMarkIndex = [](uint32 RepetitionIt, uint32 ThreadIt, uint32 Round, uint32 MarkIt)
	{
		return ((RepetitionIt * Rounds + Round) * ThreadCount + ThreadIt) * MarksPerRound + MarkIt;
	};
	// Marks are spread pseudo-randomly over all slots, so the marks after each collect set leaf, summary and chunk bits.
	auto GetMarkedSlot = [](uint32 MarkIndex)
	{
		return MurmurFinalize32(MarkIndex) % SlotCount;
	};
	auto GetMarkedBit = [](uint32 MarkIndex)
	{
		return (MarkIndex * 7U) % BitCount;
	};

	uint32 AppliedCollectCount = 0U;
	for (uint32 RepetitionIt = 0U; RepetitionIt < Repetitions; ++RepetitionIt)
	{
		Subscriber.DeliveredBits.Reset();
		Subscriber.DeliveredBits.SetNumZeroed(static_cast<int32>(SlotIndexCount));
		Subscriber.ApplyCount = 0U;

		// A thread of its own, so that collects run between the marks even with fewer workers than marking tasks.
		std::atomic<uint32> FinishedThreadCount = 0U;
		std::atomic<uint32> CollectGeneration = 0U;
		FThread CollectThread(TEXT("NetSlotDirtyTrackerTestCollect"), [&Subscriber, &FinishedThreadCount, &CollectGeneration]()
		{
			while (FinishedThreadCount.load() < ThreadCount)
			{
				Subscriber.Collect();
				CollectGeneration.fetch_add(1U);
			}
		});

		TArray<UE::Tasks::FTask> Tasks;
		for (uint32 ThreadIt = 0U; ThreadIt < ThreadCount; ++ThreadIt)
		{
			Tasks.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION, [&SlotIds, &States, &FinishedThreadCount, &CollectGeneration, GetMarkIndex, GetMarkedSlot, GetMarkedBit, RepetitionIt, ThreadIt]()
			{
				for (uint32 Round = 0U; Round < Rounds; ++Round)
				{
					for (uint32 MarkIt = 0U; MarkIt < MarksPerRound; ++MarkIt)
					{
						const uint32 MarkIndex = GetMarkIndex(RepetitionIt, ThreadIt, Round, MarkIt);
						const FNetSlotId SlotId = SlotIds[GetMarkedSlot(MarkIndex)];
						States[SlotId.GetIndex()].store(MarkIndex + 1U, std::memory_order_relaxed);
						FNetSlotDirtyTracker::MarkDirty(SlotId, GetMarkedBit(MarkIndex));

						// Waits for a whole collect after each burst, so that collects stay small and frequent instead of being outpaced by the marks.
						if ((MarkIt + 1U) % MarksPerBurst == 0U)
						{
							const uint32 BurstGeneration = CollectGeneration.load();
							while (CollectGeneration.load() < BurstGeneration + 2U)
							{
								FPlatformProcess::YieldThread();
							}
						}
					}
				}
				FinishedThreadCount.fetch_add(1U);
			}));
		}
		UE::Tasks::Wait(Tasks);
		CollectThread.Join();
		Subscriber.Collect();
		AppliedCollectCount += Subscriber.ApplyCount;

		bool bAllMarksDelivered = true;
		for (uint32 ThreadIt = 0U; ThreadIt < ThreadCount; ++ThreadIt)
		{
			for (uint32 Round = 0U; Round < Rounds; ++Round)
			{
				for (uint32 MarkIt = 0U; MarkIt < MarksPerRound; ++MarkIt)
				{
					const uint32 MarkIndex = GetMarkIndex(RepetitionIt, ThreadIt, Round, MarkIt);
					const uint32 SlotIndex = SlotIds[GetMarkedSlot(MarkIndex)].GetIndex();
					bAllMarksDelivered &= (Subscriber.DeliveredBits[SlotIndex] & (1ULL << GetMarkedBit(MarkIndex))) != 0U;
				}
			}
		}

		bool bAllStatesObserved = true;
		for (uint32 SlotIndex = 0U; SlotIndex < SlotIndexCount; ++SlotIndex)
		{
			bAllStatesObserved &= Subscriber.ObservedStates[SlotIndex] == States[SlotIndex].load(std::memory_order_relaxed);
		}
		UE_NET_ASSERT_TRUE(bAllMarksDelivered);
		UE_NET_ASSERT_TRUE(bAllStatesObserved);
	}

	UE_LOGF(LogNetSlotDirtyTrackerTest, Display, "ConcurrentMarksAcrossChunksAreNotLost: %u marks over %d chunks were delivered by %u collects",
		Repetitions * Rounds * ThreadCount * MarksPerRound, ChunkIndices.Num(), AppliedCollectCount);
}

// Only built where this plugin is instrumented by AutoRTFM, so that transactions can roll back.
#if UE_AUTORTFM_ENABLED
class FNetSlotDirtyTrackerAutoRTFMTestFixture : public FNetSlotDirtyTrackerTestFixture
{
protected:
	// Fixtures can outlive their tests, so the runtime state is only forced while a test runs.
	virtual void SetUp() override
	{
		FNetSlotDirtyTrackerTestFixture::SetUp();
		EnabledState.Emplace(AutoRTFM::ForTheRuntime::AutoRTFM_Enabled);
	}

	virtual void TearDown() override
	{
		EnabledState.Reset();
		FNetSlotDirtyTrackerTestFixture::TearDown();
	}

private:
	TOptional<AutoRTFM::Testing::FEnabledStateResetterScoped> EnabledState;
};

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerAutoRTFMTestFixture, MarkInAbortedTransactionIsKept)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	const FNetSlotId SlotId = Subscriber.Subscribe();

	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([SlotId]()
	{
		FNetSlotDirtyTracker::MarkDirty(SlotId, 3U);
		AutoRTFM::AbortTransaction();
	});
	UE_NET_ASSERT_TRUE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);

	Subscriber.Collect();
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, 3U));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerAutoRTFMTestFixture, CollectInTransactionKeepsFullInboxOfIdleSubscriber)
{
	FTestSlotDirtySubscriber& SubscriberA = AddSubscriber();
	FTestSlotDirtySubscriber& SubscriberB = AddSubscriber();
	const FNetSlotId SlotId = SubscriberA.Subscribe();
	SubscriberB.Subscribe(SlotId);

	TGuardConsoleVariable<int32> MaxInboxBytesOverride(TEXT("net.Iris.SlotDirtyTracker.MaxInboxBytes"), 1);
	FNetSlotDirtyTracker::MarkDirty(SlotId, 15U);
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&SubscriberB]()
	{
		SubscriberB.Collect();
		AutoRTFM::AbortTransaction();
	});
	UE_NET_ASSERT_TRUE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);
	UE_NET_ASSERT_EQ(SubscriberA.ApplyCount, 0U);

	SubscriberA.Collect();
	UE_NET_ASSERT_EQ(SubscriberA.ApplyCount, 1U);
	UE_NET_ASSERT_TRUE(SubscriberA.IsBitDirty(SlotId, 15U));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerAutoRTFMTestFixture, CollectReleasesEntriesOnCommitOnly)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	const FNetSlotId SlotId = Subscriber.Subscribe();
	FNetSlotDirtyTracker::MarkDirty(SlotId, 4U);

	const AutoRTFM::ETransactionResult AbortResult = AutoRTFM::Transact([&Subscriber]()
	{
		Subscriber.Collect();
		AutoRTFM::AbortTransaction();
	});
	UE_NET_ASSERT_TRUE(AbortResult == AutoRTFM::ETransactionResult::AbortedByRequest);
	UE_NET_ASSERT_EQ(Subscriber.ApplyCount, 0U);

	const AutoRTFM::ETransactionResult CommitResult = AutoRTFM::Transact([&Subscriber]()
	{
		Subscriber.Collect();
	});
	UE_NET_ASSERT_TRUE(CommitResult == AutoRTFM::ETransactionResult::Committed);
	UE_NET_ASSERT_EQ(Subscriber.ApplyCount, 1U);
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, 4U));

	Subscriber.Collect();
	UE_NET_ASSERT_EQ(Subscriber.ApplyCount, 1U);
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerAutoRTFMTestFixture, SubscriberIsBusyUntilTransactionCompletes)
{
	FTestSlotDirtySubscriber& SubscriberA = AddSubscriber();
	FTestSlotDirtySubscriber& SubscriberB = AddSubscriber();
	const FNetSlotId SlotId = SubscriberA.Subscribe();
	SubscriberB.Subscribe(SlotId);
	TGuardConsoleVariable<int32> MaxInboxBytesOverride(TEXT("net.Iris.SlotDirtyTracker.MaxInboxBytes"), 1);

	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&SubscriberA, &SubscriberB, SlotId]()
	{
		SubscriberA.Collect();
		FNetSlotDirtyTracker::MarkDirty(SlotId, 6U);
		SubscriberB.Collect();
	});
	UE_NET_ASSERT_TRUE(Result == AutoRTFM::ETransactionResult::Committed);
	UE_NET_ASSERT_FALSE(SubscriberA.IsBitDirty(SlotId, 6U));

	FNetSlotDirtyTracker::MarkDirty(SlotId, 7U);
	SubscriberB.Collect();
	UE_NET_ASSERT_TRUE(SubscriberA.IsBitDirty(SlotId, 6U));
	UE_NET_ASSERT_TRUE(SubscriberA.IsBitDirty(SlotId, 7U));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerAutoRTFMTestFixture, SubscribeInAbortedTransactionReleasesSlot)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();

	FNetSlotId SlotIdInTransaction;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&Subscriber, &SlotIdInTransaction]()
	{
		const FNetSlotId SlotId = Subscriber.Subscribe();
		UE_AUTORTFM_OPEN
		{
			SlotIdInTransaction = SlotId;
		};
		AutoRTFM::AbortTransaction();
	});
	UE_NET_ASSERT_TRUE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);
	UE_NET_ASSERT_TRUE(SlotIdInTransaction.IsValid());
	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(SlotIdInTransaction));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerAutoRTFMTestFixture, UnsubscribeIsReleasedOnCommitOnly)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	const FNetSlotId SlotId = Subscriber.Subscribe();

	const AutoRTFM::ETransactionResult AbortResult = AutoRTFM::Transact([&Subscriber, SlotId]()
	{
		Subscriber.Unsubscribe(SlotId);
		AutoRTFM::AbortTransaction();
	});
	UE_NET_ASSERT_TRUE(AbortResult == AutoRTFM::ETransactionResult::AbortedByRequest);
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));

	FNetSlotDirtyTracker::MarkDirty(SlotId, 8U);
	Subscriber.Collect();
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, 8U));

	const AutoRTFM::ETransactionResult CommitResult = AutoRTFM::Transact([&Subscriber, SlotId]()
	{
		Subscriber.Unsubscribe(SlotId);
	});
	UE_NET_ASSERT_TRUE(CommitResult == AutoRTFM::ETransactionResult::Committed);
	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerAutoRTFMTestFixture, ResubscribeInTransactionKeepsSlot)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	const FNetSlotId SlotId = Subscriber.Subscribe();

	const AutoRTFM::ETransactionResult CommitResult = AutoRTFM::Transact([&Subscriber, SlotId]()
	{
		Subscriber.Unsubscribe(SlotId);
		Subscriber.Subscribe(SlotId);
	});
	UE_NET_ASSERT_TRUE(CommitResult == AutoRTFM::ETransactionResult::Committed);
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));

	const AutoRTFM::ETransactionResult AbortResult = AutoRTFM::Transact([&Subscriber, SlotId]()
	{
		Subscriber.Unsubscribe(SlotId);
		Subscriber.Subscribe(SlotId);
		AutoRTFM::AbortTransaction();
	});
	UE_NET_ASSERT_TRUE(AbortResult == AutoRTFM::ETransactionResult::AbortedByRequest);
	UE_NET_ASSERT_TRUE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));

	FNetSlotDirtyTracker::MarkDirty(SlotId, 9U);
	Subscriber.Collect();
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, 9U));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerAutoRTFMTestFixture, AbortedUnsubscribeKeepsMarksCollectedInTransaction)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	const FNetSlotId SlotId = Subscriber.Subscribe();
	FNetSlotDirtyTracker::MarkDirty(SlotId, 3U);

	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&Subscriber, SlotId]()
	{
		Subscriber.Unsubscribe(SlotId);
		Subscriber.Collect();
		AutoRTFM::AbortTransaction();
	});
	UE_NET_ASSERT_TRUE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);

	Subscriber.Collect();
	UE_NET_ASSERT_TRUE(Subscriber.IsBitDirty(SlotId, 3U));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerAutoRTFMTestFixture, AbortedUnsubscribeKeepsMarksCollectedByOtherSubscriber)
{
	FTestSlotDirtySubscriber& SubscriberA = AddSubscriber();
	FTestSlotDirtySubscriber& SubscriberB = AddSubscriber();
	const FNetSlotId SlotId = SubscriberA.Subscribe();
	SubscriberB.Subscribe(SlotId);

	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&SubscriberA, &SubscriberB, SlotId]()
	{
		SubscriberA.Unsubscribe(SlotId);
		FNetSlotDirtyTracker::MarkDirty(SlotId, 10U);
		SubscriberB.Collect();
		AutoRTFM::AbortTransaction();
	});
	UE_NET_ASSERT_TRUE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);

	SubscriberA.Collect();
	UE_NET_ASSERT_TRUE(SubscriberA.IsBitDirty(SlotId, 10U));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerAutoRTFMTestFixture, AbortedUnsubscribeWithoutSubscriptionAddsNone)
{
	FTestSlotDirtySubscriber& SubscriberA = AddSubscriber();
	FTestSlotDirtySubscriber& SubscriberB = AddSubscriber();
	const FNetSlotId SlotId = SubscriberA.Subscribe();

	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&SubscriberB, SlotId]()
	{
		SubscriberB.Unsubscribe(SlotId);
		AutoRTFM::AbortTransaction();
	});
	UE_NET_ASSERT_TRUE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);

	FNetSlotDirtyTracker::MarkDirty(SlotId, 11U);
	SubscriberB.Collect();
	UE_NET_ASSERT_FALSE(SubscriberB.IsBitDirty(SlotId, 11U));
	UE_NET_ASSERT_TRUE(SubscriberA.Unsubscribe(SlotId));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerAutoRTFMTestFixture, AbortedSubscribeReleasesSlotLeftWithoutSubscribers)
{
	FTestSlotDirtySubscriber& SubscriberA = AddSubscriber();
	FTestSlotDirtySubscriber& SubscriberB = AddSubscriber();
	const FNetSlotId SlotId = SubscriberA.Subscribe();

	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&SubscriberA, &SubscriberB, SlotId]()
	{
		SubscriberB.Subscribe(SlotId);
		UE_AUTORTFM_OPEN
		{
			SubscriberA.Unsubscribe(SlotId);
		};
		AutoRTFM::AbortTransaction();
	});
	UE_NET_ASSERT_TRUE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);
	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));
}

UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerAutoRTFMTestFixture, ResubscribeInAbortedNestedTransactionKeepsUnsubscribe)
{
	FTestSlotDirtySubscriber& Subscriber = AddSubscriber();
	const FNetSlotId SlotId = Subscriber.Subscribe();

	AutoRTFM::ETransactionResult NestedResult = AutoRTFM::ETransactionResult::Committed;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&Subscriber, &NestedResult, SlotId]()
	{
		Subscriber.Unsubscribe(SlotId);
		NestedResult = AutoRTFM::Transact([&Subscriber, SlotId]()
		{
			Subscriber.Subscribe(SlotId);
			AutoRTFM::AbortTransaction();
		});
	});
	UE_NET_ASSERT_TRUE(Result == AutoRTFM::ETransactionResult::Committed);
	UE_NET_ASSERT_TRUE(NestedResult == AutoRTFM::ETransactionResult::AbortedByRequest);
	UE_NET_ASSERT_FALSE(FNetSlotDirtyTracker::IsLiveSlot(SlotId));
}
#endif

// Compares marking and collecting with the slot tracker to the map based global dirty tracker.
// Run with -NetSlotDirtyTrackerBenchmark for a larger scene with cold caches, the default only checks that the comparison runs.
UE_NET_TEST_FIXTURE(FNetSlotDirtyTrackerTestFixture, BenchmarkMarkAndCollect)
{
	const bool bIsBenchmark = FParse::Param(FCommandLine::Get(), TEXT("NetSlotDirtyTrackerBenchmark"));
	const uint32 ObjectCount = bIsBenchmark ? 100000U : 1000U;
	const uint32 DirtyObjectCount = ObjectCount / 10U;
	const uint32 Frames = bIsBenchmark ? 200U : 4U;
	constexpr uint32 PropertyCount = 40U;
	constexpr uint32 MarksPerObject = 4U;

	// Writing a buffer larger than the cache of a core makes the timed code start with cold caches like on a busy game thread.
	TArray<uint64> CacheEvictionBuffer;
	if (bIsBenchmark)
	{
		CacheEvictionBuffer.SetNumZeroed(8 * 1024 * 1024);
	}
	auto EvictCaches = [&CacheEvictionBuffer]()
	{
		for (uint64& Value : CacheEvictionBuffer)
		{
			++Value;
		}
	};

	// A random order keeps hardware prefetchers from hiding cache misses, which they can't do for marks from gameplay code.
	// The ids are copied in that order and read in sequence, so that only the trackers' own memory is accessed at random.
	TArray<uint32> DirtyOrder;
	for (uint32 ObjectIt = 0U; ObjectIt < ObjectCount; ++ObjectIt)
	{
		DirtyOrder.Add(ObjectIt);
	}
	FRandomStream RandomStream(4711);
	Algo::RandomShuffle(DirtyOrder, RandomStream);
	auto GetDirtyOrderIndex = [ObjectCount, DirtyObjectCount](uint32 Frame, uint32 DirtyIt)
	{
		return (Frame * DirtyObjectCount + DirtyIt) % ObjectCount;
	};

	uint64 Checksum = 0U;

	double GlobalTrackerMarkSeconds = 0.0;
	double GlobalTrackerCollectSeconds = 0.0;
	{
		FGlobalDirtyNetObjectTracker::FPollHandle PollHandle = FGlobalDirtyNetObjectTracker::CreatePoller(FGlobalDirtyNetObjectTracker::FPreResetDelegate());
		// Handles need live objects to be distinct.
		TArray<TStrongObjectPtr<UObject>> Objects;
		TArray<FNetHandle> Handles;
		for (uint32 ObjectIt = 0U; ObjectIt < ObjectCount; ++ObjectIt)
		{
			UObject* Object = NewObject<UTestReplicatedIrisPushModelComponentWithObjectReference>(GetTransientPackage(), NAME_None, RF_Transient);
			Objects.Emplace(Object);
			Handles.Add(FNetHandleManager::GetOrCreateNetHandle(Object));
		}

		TArray<FNetHandle> DirtyHandles;
		for (const uint32 ObjectIndex : DirtyOrder)
		{
			DirtyHandles.Add(Handles[ObjectIndex]);
		}

		// Drops marks left by earlier tests, so that the checksum only counts this benchmark's marks.
		FGlobalDirtyNetObjectTracker::ResetDirtyNetObjects(PollHandle);
		const bool bIsGlobalTrackerClean = FGlobalDirtyNetObjectTracker::IsUsingPerPropertyDirtyTracking() ? FGlobalDirtyNetObjectTracker::GetDirtyNetObjectsAndProperties(PollHandle).IsEmpty() : FGlobalDirtyNetObjectTracker::GetDirtyNetObjects(PollHandle).IsEmpty();
		UE_NET_ASSERT_TRUE(bIsGlobalTrackerClean);
		FGlobalDirtyNetObjectTracker::ResetDirtyNetObjects(PollHandle);

		for (uint32 Frame = 0U; Frame < Frames; ++Frame)
		{
			EvictCaches();
			const double MarkStart = FPlatformTime::Seconds();
			for (uint32 DirtyIt = 0U; DirtyIt < DirtyObjectCount; ++DirtyIt)
			{
				const FNetHandle Handle = DirtyHandles[GetDirtyOrderIndex(Frame, DirtyIt)];
				for (uint32 MarkIt = 0U; MarkIt < MarksPerObject; ++MarkIt)
				{
					const int32 RepIndex = static_cast<int32>((MarkIt * 11U + Frame) % PropertyCount);
					FGlobalDirtyNetObjectTracker::MarkNetObjectStateDirty(Handle, RepIndex, RepIndex);
				}
			}
			const double MarkEnd = FPlatformTime::Seconds();

			EvictCaches();
			const double CollectStart = FPlatformTime::Seconds();
			if (FGlobalDirtyNetObjectTracker::IsUsingPerPropertyDirtyTracking())
			{
				for (const FGlobalDirtyNetObjectTracker::FDirtyHandleAndPropertyMap::ElementType& Element : FGlobalDirtyNetObjectTracker::GetDirtyNetObjectsAndProperties(PollHandle))
				{
					for (const uint32 Word : Element.Value)
					{
						Checksum += FPlatformMath::CountBits(Word);
					}
				}
			}
			else
			{
				for (const FNetHandle& Handle : FGlobalDirtyNetObjectTracker::GetDirtyNetObjects(PollHandle))
				{
					Checksum += Handle.GetId();
				}
			}
			FGlobalDirtyNetObjectTracker::ResetDirtyNetObjects(PollHandle);
			const double CollectEnd = FPlatformTime::Seconds();

			GlobalTrackerMarkSeconds += MarkEnd - MarkStart;
			GlobalTrackerCollectSeconds += CollectEnd - CollectStart;
		}
	}

	class FCountingSubscriber : public INetSlotDirtySubscriber
	{
	public:
		virtual void ApplyDirtySlots(const FNetSlotDirtyBatch& Batch) override
		{
			for (const FNetSlotDirtyBatch::FEntry& Entry : Batch.GetEntries())
			{
				Batch.ForAllSetBits(Entry, [this](uint32)
				{
					++BitCount;
				});
			}
		}

		uint64 BitCount = 0U;
	};

	double SlotTrackerMarkSeconds = 0.0;
	double SlotTrackerCollectSeconds = 0.0;
	{
		FCountingSubscriber CountingSubscriber;
		const FNetSlotDirtyTracker::FSubscriberId SubscriberId = FNetSlotDirtyTracker::RegisterSubscriber(&CountingSubscriber);
		TArray<FNetSlotId> SlotIds;
		for (uint32 ObjectIt = 0U; ObjectIt < ObjectCount; ++ObjectIt)
		{
			SlotIds.Add(FNetSlotDirtyTracker::Subscribe(SubscriberId, FNetSlotId(), PropertyCount));
		}

		TArray<FNetSlotId> DirtySlotIds;
		for (const uint32 ObjectIndex : DirtyOrder)
		{
			DirtySlotIds.Add(SlotIds[ObjectIndex]);
		}

		for (uint32 Frame = 0U; Frame < Frames; ++Frame)
		{
			EvictCaches();
			const double MarkStart = FPlatformTime::Seconds();
			for (uint32 DirtyIt = 0U; DirtyIt < DirtyObjectCount; ++DirtyIt)
			{
				const FNetSlotId SlotId = DirtySlotIds[GetDirtyOrderIndex(Frame, DirtyIt)];
				for (uint32 MarkIt = 0U; MarkIt < MarksPerObject; ++MarkIt)
				{
					const uint32 RepIndex = (MarkIt * 11U + Frame) % PropertyCount;
					FNetSlotDirtyTracker::MarkDirty(SlotId, RepIndex);
				}
			}
			const double MarkEnd = FPlatformTime::Seconds();

			EvictCaches();
			const double CollectStart = FPlatformTime::Seconds();
			FNetSlotDirtyTracker::Collect(SubscriberId);
			FNetSlotDirtyTracker::EndCollect(SubscriberId);
			const double CollectEnd = FPlatformTime::Seconds();

			SlotTrackerMarkSeconds += MarkEnd - MarkStart;
			SlotTrackerCollectSeconds += CollectEnd - CollectStart;
		}

		FNetSlotDirtyTracker::UnregisterSubscriber(SubscriberId);
		if (FGlobalDirtyNetObjectTracker::IsUsingPerPropertyDirtyTracking())
		{
			UE_NET_ASSERT_EQ(CountingSubscriber.BitCount, Checksum);
		}
	}

	const double MarkCount = double(Frames) * DirtyObjectCount * MarksPerObject;
	UE_LOGF(LogNetSlotDirtyTrackerTest, Display, "Marks per frame %u, frames %u, objects %u", DirtyObjectCount * MarksPerObject, Frames, ObjectCount);
	UE_LOGF(LogNetSlotDirtyTrackerTest, Display, "FGlobalDirtyNetObjectTracker: mark %.2f ns per mark, collect %.3f ms per frame", GlobalTrackerMarkSeconds * 1.0e9 / MarkCount, GlobalTrackerCollectSeconds * 1.0e3 / Frames);
	UE_LOGF(LogNetSlotDirtyTrackerTest, Display, "FNetSlotDirtyTracker: mark %.2f ns per mark, collect %.3f ms per frame", SlotTrackerMarkSeconds * 1.0e9 / MarkCount, SlotTrackerCollectSeconds * 1.0e3 / Frames);
}

}
