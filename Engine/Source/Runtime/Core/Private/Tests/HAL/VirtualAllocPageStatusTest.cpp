// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/VirtualAllocPageStatus.h"

#if UE_VIRTUALALLOC_PAGE_STATUS_ENABLED

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVirtualAllocPageStatusTombstoneTest, "System.Core.HAL.VirtualAllocPageStatus.TombstoneReinsert", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FVirtualAllocPageStatusTombstoneTest::RunTest(const FString& Parameters)
{
	FHashMapLinearProbingVAlloc Map;
	Map.Init(4096);

	const uint64 KeyA = 5;
	const uint64 KeyB = KeyA + (1ull << 20);
	const uint64 KeyC = KeyA + (1ull << 21);
	const uint64 KeyD = KeyA + (1ull << 22);

	Map.FindOrAdd(KeyA, 111);
	Map.FindOrAdd(KeyB, 222);

	// KeyB is in the next bucket of the chain. Thus the remove of KeyA writes a tombstone into the home bucket of KeyB.
	TestEqual(TEXT("Existing key after tombstone: RemoveAndGetValue returns the value of KeyA"), Map.RemoveAndGetValue(KeyA, 0), 111ull);

	// Previously, FindOrAdd did not examine the buckets after the tombstone. It wrote a second
	// entry for KeyB into the tombstone and returned ValueIfMissing, not 222.
	TestEqual(TEXT("Existing key after tombstone: FindOrAdd returns the value of KeyB"), Map.FindOrAdd(KeyB, 0), 222ull);
	if (const uint64* FoundB = Map.Find(KeyB); TestNotNull(TEXT("Existing key after tombstone: Find returns an entry for KeyB"), FoundB))
	{
		TestEqual(TEXT("Existing key after tombstone: Find returns the value of KeyB"), *FoundB, 222ull);
	}

	TestEqual(TEXT("Existing key after tombstone: RemoveAndGetValue returns the value of KeyB"), Map.RemoveAndGetValue(KeyB, 0xDEAD), 222ull);
	TestEqual(TEXT("Existing key after tombstone: a second remove of KeyB returns ValueIfMissing"), Map.RemoveAndGetValue(KeyB, 0xDEAD), 0xDEADull);

	// The map must continue to insert keys that are not in the map into tombstones.
	Map.FindOrAdd(KeyA, 111);
	Map.FindOrAdd(KeyB, 222);
	Map.FindOrAdd(KeyC, 333);
	TestEqual(TEXT("Tombstone reuse: RemoveAndGetValue returns the value of KeyB"), Map.RemoveAndGetValue(KeyB, 0), 222ull);
	TestEqual(TEXT("Tombstone reuse: FindOrAdd inserts KeyD and returns its value"), Map.FindOrAdd(KeyD, 444), 444ull);
	if (const uint64* FoundD = Map.Find(KeyD); TestNotNull(TEXT("Tombstone reuse: Find returns an entry for KeyD"), FoundD))
	{
		TestEqual(TEXT("Tombstone reuse: Find returns the value of KeyD"), *FoundD, 444ull);
	}
	TestEqual(TEXT("Tombstone reuse: RemoveAndGetValue returns the value of KeyA"), Map.RemoveAndGetValue(KeyA, 0), 111ull);
	TestEqual(TEXT("Tombstone reuse: RemoveAndGetValue returns the value of KeyC"), Map.RemoveAndGetValue(KeyC, 0), 333ull);
	TestEqual(TEXT("Tombstone reuse: RemoveAndGetValue returns the value of KeyD"), Map.RemoveAndGetValue(KeyD, 0), 444ull);

	return true;
}

#endif // UE_VIRTUALALLOC_PAGE_STATUS_ENABLED
#endif // WITH_DEV_AUTOMATION_TESTS
