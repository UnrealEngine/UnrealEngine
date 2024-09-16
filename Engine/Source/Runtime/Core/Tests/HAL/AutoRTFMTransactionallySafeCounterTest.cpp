// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Misc/App.h"
#include "AutoRTFM/AutoRTFM.h"
#include "Misc/TransactionallySafeCounter.h"
#include "HAL/ThreadSafeCounter.h"
#include "HAL/ThreadSafeCounter64.h"

#if WITH_DEV_AUTOMATION_TESTS

#define CHECK_EQ(A, B) \
	do { TestEqual(TEXT(__FILE__ ":" UE_STRINGIZE(__LINE__) ": TestEqual(" #A ", " #B ")"), int(A), int(B)); } while (0)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoRTFMTransactionallySafeCounter, "AutoRTFM + TransactionallySafeCounter", \
	EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | \
	EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext)

bool FAutoRTFMTransactionallySafeCounter::RunTest(const FString& Parameters)
{
	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		ExecutionInfo.AddEvent(FAutomationEvent(EAutomationEventType::Info,
			TEXT("SKIPPED 'FAutoRTFMTransactionallySafeCounter' test. AutoRTFM disabled.")));
		return true;
	}

	auto TestWithType = [&](auto TypedObject)
	{
		using CounterType = decltype(TypedObject);

		{
			// It should be safe to increment a counter.
			CounterType Counter;
			CHECK_EQ(Counter.GetValue(), 0);
			CHECK_EQ(Counter.Increment(), 1);
			CHECK_EQ(Counter.GetValue(), 1);
		}

		AutoRTFM::Transact([&]
		{
			// It should be safe to increment a counter inside a transaction.
			CounterType Counter;
			CHECK_EQ(Counter.GetValue(), 0);
			CHECK_EQ(Counter.Increment(), 1);
			CHECK_EQ(Counter.GetValue(), 1);
		});

		// Incrementing a counter is cancelled out when AbortTransaction is called.
		{
			CounterType Counter;
			CHECK_EQ(Counter.Increment(), 1);

			AutoRTFM::Transact([&]
			{
				// It should be safe to increment a counter inside a transaction.
				CHECK_EQ(Counter.Increment(), 2);
				CHECK_EQ(Counter.Add(2), 2);
				CHECK_EQ(Counter.GetValue(), 4);
				AutoRTFM::AbortTransaction();
			});

			// Rollback will bring the counter value back to 1.
			CHECK_EQ(Counter.GetValue(), 1);

			AutoRTFM::Transact([&]
			{
				// A second aborted transaction should work just as well as the first time.
				CHECK_EQ(Counter.Decrement(), 0);
				CHECK_EQ(Counter.Subtract(2), 0);
				CHECK_EQ(Counter.GetValue(), -2);
				AutoRTFM::AbortTransaction();
			});

			// Again we should have rolled back to 1.
			CHECK_EQ(Counter.GetValue(), 1);
		}

		// Verify that transaction nests work normally when committed.
		{
			CounterType Counter;

			AutoRTFM::Transact([&]
			{
				Counter.Add(100);
				CHECK_EQ(Counter.GetValue(), 100);

				AutoRTFM::Transact([&]
				{
					Counter.Add(1000);
					CHECK_EQ(Counter.GetValue(), 1100);

					AutoRTFM::Transact([&]
					{
						Counter.Add(9999);
						Counter.Increment();
						CHECK_EQ(Counter.GetValue(), 11100);
					});

					CHECK_EQ(Counter.GetValue(), 11100);
				});

				CHECK_EQ(Counter.GetValue(), 11100);
			});

			CHECK_EQ(Counter.GetValue(), 11100);
		}


		// Verify that transaction nests work normally when aborted.
		{
			CounterType Counter;

			AutoRTFM::Transact([&]
			{
				Counter.Add(100);
				CHECK_EQ(Counter.GetValue(), 100);

				AutoRTFM::Transact([&]
				{
					Counter.Add(1000);
					CHECK_EQ(Counter.GetValue(), 1100);

					AutoRTFM::Transact([&]
					{
						Counter.Add(9999);
						Counter.Increment();
						CHECK_EQ(Counter.GetValue(), 11100);

						AutoRTFM::AbortTransaction();
					});

					CHECK_EQ(Counter.GetValue(), 1100);
					AutoRTFM::AbortTransaction();
				});

				CHECK_EQ(Counter.GetValue(), 100);
				AutoRTFM::AbortTransaction();
			});

			CHECK_EQ(Counter.GetValue(), 0);
		}
	};

	TestWithType(TTransactionallySafeCounter<FThreadSafeCounter>());
	TestWithType(TTransactionallySafeCounter<FThreadSafeCounter64>());

	return true;
}

#undef CHECK_EQ

#endif  // WITH_DEV_AUTOMATION_TESTS
