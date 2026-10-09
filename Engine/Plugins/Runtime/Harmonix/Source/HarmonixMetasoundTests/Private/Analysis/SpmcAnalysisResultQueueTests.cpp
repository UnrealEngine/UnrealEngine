// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMetasound/Analysis/SpmcAnalysisResultQueue.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace HarmonixMetasoundTests::SpmcAnalysisResultQueue
{
	using FQueue = HarmonixMetasound::Analysis::FSpmcAnalysisResultQueue<int32>;

	// Small enough that six writes wrap past a cursor sitting one slot in.
	constexpr int32 LapTestNumItems = 4;

	void Write(FQueue& Queue, int32 Value)
	{
		FQueue::FScopedItemWriteRef WriteRef = Queue.GetNextAtomicWriteSlot();
		*WriteRef = Value;
	}

	// Returns a cursor over four written entries with the first consumed, so the cursor has an
	// established serial to compare against.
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
		FSpmcQueueConsumeIsContinuousTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.ConsumeIsContinuous",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueueConsumeIsContinuousTest::RunTest(const FString&)
	{
		FQueue Queue(8);
		FQueue::FReadCursor Cursor(Queue);

		Write(Queue, 10);
		Write(Queue, 20);
		UTEST_EQUAL("Two entries available", Cursor.NumDataAvailable(), 2);

		// The first read has no previous serial to compare against.
		{
			FQueue::FScopedItemConsumeRef ConsumeRef = Cursor.ConsumeNext();
			UTEST_TRUE("First consume has an entry", static_cast<bool>(ConsumeRef));
			UTEST_EQUAL("First consume value", *ConsumeRef, 10);
			UTEST_FALSE("First consume is continuous", ConsumeRef.DiscontinuityDetectedInLastRead);
		}
		{
			FQueue::FScopedItemConsumeRef ConsumeRef = Cursor.ConsumeNext();
			UTEST_TRUE("Second consume has an entry", static_cast<bool>(ConsumeRef));
			UTEST_EQUAL("Second consume value", *ConsumeRef, 20);
			UTEST_FALSE("Second consume is continuous", ConsumeRef.DiscontinuityDetectedInLastRead);
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueuePeekNextIsContinuousTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.PeekNextIsContinuous",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueuePeekNextIsContinuousTest::RunTest(const FString&)
	{
		FQueue Queue(8);
		FQueue::FReadCursor Cursor = MakeStartedCursor(Queue);

		FQueue::FScopedItemPeekRef PeekRef = Cursor.PeekNext();
		UTEST_TRUE("PeekNext has an entry", static_cast<bool>(PeekRef));
		UTEST_EQUAL("PeekNext value", *PeekRef, 20);
		UTEST_FALSE("PeekNext is continuous", PeekRef.DiscontinuityDetectedInLastRead);

		return true;
	}

	// PeekAhead(N) must compare against the serial expected N slots ahead, not the one expected at
	// the cursor.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueuePeekAheadIsContinuousTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.PeekAheadIsContinuous",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueuePeekAheadIsContinuousTest::RunTest(const FString&)
	{
		FQueue Queue(8);
		FQueue::FReadCursor Cursor = MakeStartedCursor(Queue);

		{
			FQueue::FScopedItemPeekRef PeekRef = Cursor.PeekAhead(1);
			UTEST_TRUE("PeekAhead(1) has an entry", static_cast<bool>(PeekRef));
			UTEST_EQUAL("PeekAhead(1) value", *PeekRef, 30);
			UTEST_FALSE("PeekAhead(1) is continuous", PeekRef.DiscontinuityDetectedInLastRead);
		}
		{
			FQueue::FScopedItemPeekRef PeekRef = Cursor.PeekAhead(2);
			UTEST_TRUE("PeekAhead(2) has an entry", static_cast<bool>(PeekRef));
			UTEST_EQUAL("PeekAhead(2) value", *PeekRef, 40);
			UTEST_FALSE("PeekAhead(2) is continuous", PeekRef.DiscontinuityDetectedInLastRead);
		}

		return true;
	}

	// The same requirement on the reconnect path through ConnectTo.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueuePeekAheadIntoTargetIsContinuousTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.PeekAheadIntoTargetIsContinuous",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueuePeekAheadIntoTargetIsContinuousTest::RunTest(const FString&)
	{
		FQueue Queue(8);
		FQueue::FReadCursor Cursor = MakeStartedCursor(Queue);

		FQueue::FScopedItemPeekRef Target;
		Cursor.PeekAhead(2, Target);
		UTEST_TRUE("PeekAhead(2, Target) has an entry", static_cast<bool>(Target));
		UTEST_EQUAL("PeekAhead(2, Target) value", *Target, 40);
		UTEST_FALSE("PeekAhead(2, Target) is continuous", Target.DiscontinuityDetectedInLastRead);

		return true;
	}

	// The control: a reader the writer has lapped must be told.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueueDetectsLappedReaderTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.DetectsLappedReader",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueueDetectsLappedReaderTest::RunTest(const FString&)
	{
		FQueue Queue(LapTestNumItems);
		FQueue::FReadCursor Cursor = MakeLappedCursor(Queue);

		FQueue::FScopedItemConsumeRef ConsumeRef = Cursor.ConsumeNext();
		UTEST_TRUE("ConsumeNext has an entry", static_cast<bool>(ConsumeRef));
		UTEST_TRUE("Lapped reader reports a discontinuity", ConsumeRef.DiscontinuityDetectedInLastRead);

		return true;
	}

	// Release() must not leave the previous result behind.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueueReleaseClearsDiscontinuityTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.ReleaseClearsDiscontinuity",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueueReleaseClearsDiscontinuityTest::RunTest(const FString&)
	{
		FQueue Queue(LapTestNumItems);
		FQueue::FReadCursor Cursor = MakeLappedCursor(Queue);

		FQueue::FScopedItemPeekRef PeekRef = Cursor.PeekNext();
		UTEST_TRUE("PeekNext has an entry", static_cast<bool>(PeekRef));
		UTEST_TRUE("Lapped peek reports a discontinuity", PeekRef.DiscontinuityDetectedInLastRead);

		PeekRef.Release();
		UTEST_FALSE("Released peek has no entry", static_cast<bool>(PeekRef));
		UTEST_FALSE("Released peek reports no discontinuity", PeekRef.DiscontinuityDetectedInLastRead);

		return true;
	}

	// A peek that finds too little data releases the target, which must clear the flag too.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSpmcQueueFailedPeekClearsDiscontinuityTest,
		"Harmonix.Metasound.Analysis.SpmcAnalysisResultQueue.FailedPeekClearsDiscontinuity",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpmcQueueFailedPeekClearsDiscontinuityTest::RunTest(const FString&)
	{
		FQueue Queue(LapTestNumItems);
		FQueue::FReadCursor Cursor = MakeLappedCursor(Queue);

		FQueue::FScopedItemPeekRef Target;
		Cursor.PeekAhead(0, Target);
		UTEST_TRUE("Lapped peek has an entry", static_cast<bool>(Target));
		UTEST_TRUE("Lapped peek reports a discontinuity", Target.DiscontinuityDetectedInLastRead);

		// Far beyond what is available, so the target is released and nothing reconnected.
		Cursor.PeekAhead(64, Target);
		UTEST_FALSE("Failed peek has no entry", static_cast<bool>(Target));
		UTEST_FALSE("Failed peek reports no discontinuity", Target.DiscontinuityDetectedInLastRead);

		return true;
	}
}

#endif
