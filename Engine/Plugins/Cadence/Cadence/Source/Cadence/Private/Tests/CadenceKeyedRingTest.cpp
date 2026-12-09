// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceKeyedRing.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Cadence::Tests::Private
{
	struct FKeyedEntry
	{
		uint64 Frame = TNumericLimits<uint64>::Max();
		int32 Value = 0;
	};

	/** An element whose key defaults to a real frame, so only the ring's own stamp keeps its slots unclaimed. */
	struct FUnstampedEntry
	{
		uint64 Frame = 0;
	};
}

/** The keyed ring alone: claim, find, aliasing, the oldest held key, resizing, reset and the empty key. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceKeyedRingTest, "Cadence.KeyedRing",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCadenceKeyedRingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence;
	using FEntry = UE::Cadence::Tests::Private::FKeyedEntry;
	using FRing = TCadenceKeyedRing<FEntry, &FEntry::Frame>;

	FRing Ring;
	TestFalse(TEXT("an unsized ring is not allocated"), Ring.IsAllocated());
	TestNull(TEXT("and finds nothing"), Ring.Find(3));
	TestFalse(TEXT("and has no newest key"), Ring.HasAny());
	TestEqual(TEXT("and holds nothing"), Ring.OldestHeld(), FRing::NoKey);

	Ring.SetCapacity(0);
	TestEqual(TEXT("a capacity under one is one slot, so a key always maps somewhere"), Ring.Capacity(), 1);
	Ring.SetCapacity(4);
	TestEqual(TEXT("the capacity is what was set"), Ring.Capacity(), 4);
	TestNull(TEXT("an empty slot is not found by its key"), Ring.Find(0));
	TestNull(TEXT("the empty key is held by no slot"), Ring.Find(FRing::NoKey));

	Ring.Claim(5).Value = 50;
	TestNotNull(TEXT("a claimed key is found"), Ring.Find(5));
	TestEqual(TEXT("with what was written"), Ring.Find(5)->Value, 50);
	TestEqual(TEXT("and is the newest"), Ring.Newest(), static_cast<uint64>(5));
	TestEqual(TEXT("the oldest held is newest minus capacity plus one"), Ring.OldestHeld(), static_cast<uint64>(2));
	TestNull(TEXT("the key that aliases the same slot is not found"), Ring.Find(1));
	TestNull(TEXT("nor the one four ahead"), Ring.Find(9));

	Ring.Claim(3).Value = 30;
	TestEqual(TEXT("an older claim does not lower the newest"), Ring.Newest(), static_cast<uint64>(5));
	TestEqual(TEXT("and both keys are held"), Ring.Find(3)->Value + Ring.Find(5)->Value, 80);

	FEntry& Reclaimed = Ring.Claim(9);
	TestEqual(TEXT("claiming an aliasing key keeps the slot's contents for the caller to reset"), Reclaimed.Value, 50);
	TestNull(TEXT("and the key it replaced is gone"), Ring.Find(5));
	TestEqual(TEXT("and the newest moved up"), Ring.Newest(), static_cast<uint64>(9));
	TestEqual(TEXT("so the oldest held moved with it"), Ring.OldestHeld(), static_cast<uint64>(6));
	TestNotNull(TEXT("a key whose slot was not reclaimed is still found, older than the oldest held or not"), Ring.Find(3));

	Ring.SetCapacity(4);
	TestNotNull(TEXT("setting the same capacity keeps the slots"), Ring.Find(9));
	Ring.SetCapacity(8);
	TestFalse(TEXT("a new capacity empties the ring"), Ring.HasAny());
	TestNull(TEXT("and forgets every key"), Ring.Find(9));
	TestEqual(TEXT("at the new capacity"), Ring.Capacity(), 8);

	Ring.Claim(0).Value = 1;
	TestEqual(TEXT("the oldest held never goes below zero"), Ring.OldestHeld(), static_cast<uint64>(0));
	Ring.Reset();
	TestFalse(TEXT("reset forgets the newest"), Ring.HasAny());
	TestEqual(TEXT("and keeps the capacity"), Ring.Capacity(), 8);
	TestEqual(TEXT("and defaults every slot"), Ring.SlotFor(0).Value, 0);
	Ring.Empty();
	TestFalse(TEXT("empty frees the slots"), Ring.IsAllocated());

	using FUnstamped = UE::Cadence::Tests::Private::FUnstampedEntry;
	TCadenceKeyedRing<FUnstamped, &FUnstamped::Frame> Unstamped;
	Unstamped.SetCapacity(4);
	TestNull(TEXT("a sized ring stamps its slots unclaimed whatever the element's default key"), Unstamped.Find(0));
	Unstamped.Claim(0);
	TestNotNull(TEXT("until the key is claimed"), Unstamped.Find(0));
	Unstamped.Reset();
	TestNull(TEXT("and a reset stamps them unclaimed again"), Unstamped.Find(0));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
