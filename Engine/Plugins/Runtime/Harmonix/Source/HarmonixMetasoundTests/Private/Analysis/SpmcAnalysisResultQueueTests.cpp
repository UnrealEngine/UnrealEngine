// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HarmonixMetasound/Analysis/SpmcAnalysisResultQueue.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace HarmonixMetasoundTests::SpmcAnalysisResultQueue
{
	using FQueue = HarmonixMetasound::Analysis::FSpmcAnalysisResultQueue<int32>;
	using FBufferPosition = HarmonixMetasound::Analysis::FBufferPosition;

	// Small enough that six writes wrap past a cursor sitting one slot in.
	constexpr int32 LapTestNumItems = 4;

	void Write(FQueue& Queue, int32 Value)
	{
		FQueue::FScopedItemWriteRef WriteRef = Queue.GetNextAtomicWriteSlot();
		*WriteRef = Value;
	}

	// Returns a cursor over four written entries with the first already consumed.
	FQueue::FReadCursor MakeStartedCursor(FQueue& Queue)
	{
		FQueue::FReadCursor Cursor(Queue);
		Write(Queue, 10);
		Write(Queue, 20);
		Write(Queue, 30);
		Write(Queue, 40);
		{
			FQueue::FScopedItemConsumeRef ConsumeRef = Cursor.ConsumeNext();
		}
		return Cursor;
	}

	// Returns a cursor whose next slot the writer has since overwritten.
	// Queue must have been constructed with LapTestNumItems.
	FQueue::FReadCursor MakeLappedCursor(FQueue& Queue)
	{
		FQueue::FReadCursor Cursor(Queue);
		Write(Queue, 0);
		{
			FQueue::FScopedItemConsumeRef ConsumeRef = Cursor.ConsumeNext();
		}
		for (int32 Value = 1; Value <= 6; ++Value)
		{
			Write(Queue, Value);
		}
		return Cursor;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueueConsumeReturnsEntriesInOrderTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.ConsumeReturnsEntriesInOrder",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueueConsumeReturnsEntriesInOrderTest::RunTest(const FString&)
	{
		FQueue Queue(8);
		FQueue::FReadCursor Cursor(Queue);

		Write(Queue, 10);
		Write(Queue, 20);
		UTEST_EQUAL("Two entries available", Cursor.NumDataAvailable(), 2);

		{
			// ConsumeNext advances the expectation, so capture it first.
			const FBufferPosition Expected = Cursor.NextRead;
			FQueue::FScopedItemConsumeRef ConsumeRef = Cursor.ConsumeNext();
			UTEST_TRUE("First consume has an entry", static_cast<bool>(ConsumeRef));
			UTEST_EQUAL("First consume value", *ConsumeRef, 10);
			UTEST_FALSE("First consume is continuous", Expected.IsDiscontinuity(ConsumeRef.Entry->SerialNumber));
		}
		{
			const FBufferPosition Expected = Cursor.NextRead;
			FQueue::FScopedItemConsumeRef ConsumeRef = Cursor.ConsumeNext();
			UTEST_TRUE("Second consume has an entry", static_cast<bool>(ConsumeRef));
			UTEST_EQUAL("Second consume value", *ConsumeRef, 20);
			UTEST_FALSE("Second consume is continuous", Expected.IsDiscontinuity(ConsumeRef.Entry->SerialNumber));
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueuePeekNextReturnsNextEntryTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.PeekNextReturnsNextEntry",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueuePeekNextReturnsNextEntryTest::RunTest(const FString&)
	{
		FQueue Queue(8);
		FQueue::FReadCursor Cursor = MakeStartedCursor(Queue);

		FQueue::FScopedItemPeekRef PeekRef = Cursor.PeekNext();
		UTEST_TRUE("PeekNext has an entry", static_cast<bool>(PeekRef));
		UTEST_EQUAL("PeekNext value", *PeekRef, 20);
		UTEST_FALSE("Slot holds the serial the cursor expects", Cursor.NextRead.IsDiscontinuity(PeekRef.Entry->SerialNumber));

		return true;
	}

	// PeekAhead(N) must land N slots past the next read, not at the cursor.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueuePeekAheadReturnsOffsetEntryTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.PeekAheadReturnsOffsetEntry",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueuePeekAheadReturnsOffsetEntryTest::RunTest(const FString&)
	{
		FQueue Queue(8);
		FQueue::FReadCursor Cursor = MakeStartedCursor(Queue);

		{
			FQueue::FScopedItemPeekRef PeekRef = Cursor.PeekAhead(1);
			UTEST_TRUE("PeekAhead(1) has an entry", static_cast<bool>(PeekRef));
			UTEST_EQUAL("PeekAhead(1) value", *PeekRef, 30);
			UTEST_FALSE("PeekAhead(1) is continuous", Cursor.PositionAhead(1).IsDiscontinuity(PeekRef.Entry->SerialNumber));
		}
		{
			FQueue::FScopedItemPeekRef PeekRef = Cursor.PeekAhead(2);
			UTEST_TRUE("PeekAhead(2) has an entry", static_cast<bool>(PeekRef));
			UTEST_EQUAL("PeekAhead(2) value", *PeekRef, 40);
			UTEST_FALSE("PeekAhead(2) is continuous", Cursor.PositionAhead(2).IsDiscontinuity(PeekRef.Entry->SerialNumber));
		}

		return true;
	}

	// Reassigning a held ref must release the old slot and take the new one.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueueReassignedPeekTakesNewSlotTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.ReassignedPeekTakesNewSlot",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueueReassignedPeekTakesNewSlotTest::RunTest(const FString&)
	{
		FQueue Queue(8);
		FQueue::FReadCursor Cursor = MakeStartedCursor(Queue);

		FQueue::FScopedItemPeekRef Target = Cursor.PeekAhead(1);
		UTEST_TRUE("PeekAhead(1) has an entry", static_cast<bool>(Target));
		UTEST_EQUAL("PeekAhead(1) value", *Target, 30);

		const auto* FirstSlot = Target.Entry;
		UTEST_TRUE("Held slot is locked", FirstSlot->Locked.test());

		Target = Cursor.PeekAhead(2);
		UTEST_TRUE("Reassigned peek has an entry", static_cast<bool>(Target));
		UTEST_EQUAL("Reassigned peek value", *Target, 40);
		UTEST_FALSE("Reassigned peek is continuous", Cursor.PositionAhead(2).IsDiscontinuity(Target.Entry->SerialNumber));
		UTEST_FALSE("Reassignment released the old slot", FirstSlot->Locked.test());

		return true;
	}

	// A lapped reader is detected by comparing the serial the cursor expects against the one the
	// slot actually holds. No flag is published; this is the whole mechanism.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueueDetectsLappedPeekTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.DetectsLappedPeek",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueueDetectsLappedPeekTest::RunTest(const FString&)
	{
		FQueue Queue(LapTestNumItems);
		FQueue::FReadCursor Cursor = MakeLappedCursor(Queue);

		FQueue::FScopedItemPeekRef PeekRef = Cursor.PeekNext();
		UTEST_TRUE("PeekNext has an entry", static_cast<bool>(PeekRef));
		UTEST_TRUE("Lapped slot holds a different serial", Cursor.NextRead.IsDiscontinuity(PeekRef.Entry->SerialNumber));

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueueDetectsLappedConsumeTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.DetectsLappedConsume",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueueDetectsLappedConsumeTest::RunTest(const FString&)
	{
		FQueue Queue(LapTestNumItems);
		FQueue::FReadCursor Cursor = MakeLappedCursor(Queue);

		const FBufferPosition Expected = Cursor.NextRead;
		FQueue::FScopedItemConsumeRef ConsumeRef = Cursor.ConsumeNext();
		UTEST_TRUE("ConsumeNext has an entry", static_cast<bool>(ConsumeRef));
		UTEST_TRUE("Lapped slot holds a different serial", Expected.IsDiscontinuity(ConsumeRef.Entry->SerialNumber));

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueueReleaseClearsEntryTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.ReleaseClearsEntry",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueueReleaseClearsEntryTest::RunTest(const FString&)
	{
		FQueue Queue(8);
		FQueue::FReadCursor Cursor = MakeStartedCursor(Queue);

		FQueue::FScopedItemPeekRef PeekRef = Cursor.PeekNext();
		UTEST_TRUE("PeekNext has an entry", static_cast<bool>(PeekRef));

		PeekRef.Release();
		UTEST_FALSE("Released peek has no entry", static_cast<bool>(PeekRef));

		return true;
	}

	// Assigning a failed peek over a held ref must release it.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueueFailedPeekReleasesTargetTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.FailedPeekReleasesTarget",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueueFailedPeekReleasesTargetTest::RunTest(const FString&)
	{
		FQueue Queue(8);
		FQueue::FReadCursor Cursor = MakeStartedCursor(Queue);

		FQueue::FScopedItemPeekRef Target = Cursor.PeekNext();
		UTEST_TRUE("Peek has an entry", static_cast<bool>(Target));

		const auto* HeldSlot = Target.Entry;
		UTEST_TRUE("Held slot is locked", HeldSlot->Locked.test());

		// Far beyond what is available, so the peek fails and the old slot is released.
		Target = Cursor.PeekAhead(64);
		UTEST_FALSE("Failed peek has no entry", static_cast<bool>(Target));
		UTEST_FALSE("Failed peek released the old slot", HeldSlot->Locked.test());

		return true;
	}
}

#endif
