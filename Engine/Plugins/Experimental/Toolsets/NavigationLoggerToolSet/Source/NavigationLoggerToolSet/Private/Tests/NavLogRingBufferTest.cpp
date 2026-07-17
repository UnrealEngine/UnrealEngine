// Copyright Epic Games, Inc. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NavLogTestFlags.h"
#include "NavLogRingBuffer.h"

static FNavLogRecord MakeSeq(int64 S)
{
	FNavLogRecord R; R.Seq = S; return R;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogRingBufferWrapTest,
	"SlateNav.RingBuffer.WrapAndDrop", NavLogTest::Flags)

bool FNavLogRingBufferWrapTest::RunTest(const FString&)
{
	FNavLogRingBuffer Buf;
	Buf.Init(3);
	for (int64 i = 1; i <= 5; ++i) { Buf.Add(MakeSeq(i)); }

	TestEqual(TEXT("Holds capacity"), Buf.Num(), 3);
	TestEqual(TEXT("Dropped two"), Buf.GetDroppedCount(), 2);

	TArray<FNavLogRecord> Newest;
	Buf.GetAllNewestFirst(Newest);
	TestEqual(TEXT("Newest first seq"), Newest[0].Seq, (int64)5);
	TestEqual(TEXT("Oldest retained seq"), Newest[2].Seq, (int64)3);

	Buf.Clear();
	TestEqual(TEXT("Cleared"), Buf.Num(), 0);
	TestEqual(TEXT("Dropped reset"), Buf.GetDroppedCount(), 0);
	return true;
}

// Regression: a buffer that was never Init()'d has Capacity==0. Reading it (as
// GetStatus()/queries do before StartFocusRecording) must NOT divide-by-zero.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogRingBufferUninitializedTest,
	"SlateNav.RingBuffer.UninitializedNoCrash", NavLogTest::Flags)

bool FNavLogRingBufferUninitializedTest::RunTest(const FString&)
{
	FNavLogRingBuffer Buf; // never Init'd -> Capacity == 0

	TArray<FNavLogRecord> NewestFirst;
	Buf.GetAllNewestFirst(NewestFirst); // exercises GetAllOldestFirst's modulo guard
	TestEqual(TEXT("Newest-first empty"), NewestFirst.Num(), 0);

	TArray<FNavLogRecord> OldestFirst;
	Buf.GetAllOldestFirst(OldestFirst);
	TestEqual(TEXT("Oldest-first empty"), OldestFirst.Num(), 0);

	TestEqual(TEXT("Num 0"), Buf.Num(), 0);
	TestEqual(TEXT("Dropped 0"), Buf.GetDroppedCount(), 0);
	return true;
}
#endif
