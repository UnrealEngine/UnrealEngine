// Copyright Epic Games, Inc. All Rights Reserved.

#include "CQTest.h"

#include "Containers/Array.h"
#include "StandardDataStores/SubsonicActiveSoundCompletionQueue.h"
#include "Templates/Tuple.h"

/**
 * Coverage of how a named sound's completions reach its instance: recorded wherever the device reports them, and
 * settled only when the data store's tick asks, in the order they arrived. That is what keeps OnFinished, and the
 * events its listeners execute, out of the action that caused the report and out of every walk of the store.
 */
namespace UE::Subsonic::Test
{
	TEST_CLASS_WITH_FLAGS(SubsonicActiveSoundCompletionQueueTest, "Audio.Subsonic.Engine",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(RecordingSettlesNothing)
		{
			FActiveSoundCompletionQueue Queue;
			Queue.Record(1, false);
			Queue.Record(2, true);

			// Recording is all a report does: nothing is settled until the tick asks.
			ASSERT_THAT(AreEqual(2, Queue.Num()));
		}

		TEST_METHOD(SettlesEveryRecordedCompletionInOrderOnce)
		{
			FActiveSoundCompletionQueue Queue;
			Queue.Record(1, false);
			Queue.Record(2, true);

			TArray<TPair<uint64, bool>> Settled;
			auto Settle = [&Settled](const uint64 AudioComponentID, const bool bFailedToStart)
			{
				Settled.Emplace(AudioComponentID, bFailedToStart);
			};

			Queue.SettleAll(Settle);
			ASSERT_THAT(AreEqual(2, Settled.Num()));
			ASSERT_THAT(IsTrue(Settled[0].Key == 1 && !Settled[0].Value));
			ASSERT_THAT(IsTrue(Settled[1].Key == 2 && Settled[1].Value));
			ASSERT_THAT(AreEqual(0, Queue.Num()));

			// The next tick has nothing left to settle.
			Queue.SettleAll(Settle);
			ASSERT_THAT(AreEqual(2, Settled.Num()));
		}

		TEST_METHOD(ACompletionRecordedWhileSettlingWaitsForTheNextTick)
		{
			FActiveSoundCompletionQueue Queue;
			Queue.Record(1, false);

			TArray<uint64> Settled;
			auto Settle = [&Queue, &Settled](const uint64 AudioComponentID, const bool /*bFailedToStart*/)
			{
				Settled.Add(AudioComponentID);

				// A sound an OnFinished event starts can report back while this tick is still settling.
				if (AudioComponentID == 1)
				{
					Queue.Record(2, true);
				}
			};

			Queue.SettleAll(Settle);
			ASSERT_THAT(AreEqual(1, Settled.Num()));
			ASSERT_THAT(AreEqual(1, Queue.Num()));

			Queue.SettleAll(Settle);
			ASSERT_THAT(AreEqual(2, Settled.Num()));
			ASSERT_THAT(IsTrue(Settled[1] == 2));
			ASSERT_THAT(AreEqual(0, Queue.Num()));
		}

		TEST_METHOD(ResetDropsEveryRecordedCompletion)
		{
			FActiveSoundCompletionQueue Queue;
			Queue.Record(1, false);
			Queue.Reset();

			bool bSettledAny = false;
			Queue.SettleAll([&bSettledAny](const uint64 /*AudioComponentID*/, const bool /*bFailedToStart*/)
			{
				bSettledAny = true;
			});
			ASSERT_THAT(IsFalse(bSettledAny));
		}
	};
} // namespace UE::Subsonic::Test
