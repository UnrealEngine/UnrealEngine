// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "AutoRTFMTestUtils.h"
#include "Catch2Includes.h"
#include "Containers/Array.h"

TEST_CASE("ScopedTransactionStack.AbortRollsBackWriteToOuterFrame")
{
	AutoRTFM::Testing::Commit([]
	{
		int Local = 1;

		AutoRTFM::Open([&]
		{
			AutoRTFM::ForTheRuntime::WithScopedTransactionStack([&]
			{
				AutoRTFM::StartTransaction();
				REQUIRE(AutoRTFM::ETransactionStatus::Executing == AutoRTFM::Close([&] { Local = 2; }));
				REQUIRE(Local == 2);
				AutoRTFM::AbortTransaction();
			});
		});

		REQUIRE(Local == 1);
	});
}

TEST_CASE("ScopedTransactionStack.CommitKeepsWriteToOuterFrame")
{
	int Result = 0;

	AutoRTFM::Testing::Commit([&]
	{
		int Local = 1;

		AutoRTFM::Open([&]
		{
			AutoRTFM::ForTheRuntime::WithScopedTransactionStack([&]
			{
				AutoRTFM::StartTransaction();
				REQUIRE(AutoRTFM::ETransactionStatus::Executing == AutoRTFM::Close([&] { Local = 2; }));
				AutoRTFM::CommitTransaction();
			});
		});

		REQUIRE(Local == 2);
		Result = Local;
	});

	REQUIRE(Result == 2);
}

TEST_CASE("ScopedTransactionStack.AbortRollsBackAllocationThroughOuterFrame")
{
	AutoRTFM::Testing::Commit([]
	{
		TArray<int> Array;

		AutoRTFM::Open([&]
		{
			AutoRTFM::ForTheRuntime::WithScopedTransactionStack([&]
			{
				AutoRTFM::StartTransaction();
				REQUIRE(AutoRTFM::ETransactionStatus::Executing == AutoRTFM::Close([&] { Array.Add(42); }));
				REQUIRE(Array.Num() == 1);
				AutoRTFM::AbortTransaction();
			});
		});

		REQUIRE(Array.IsEmpty());
		REQUIRE(Array.Max() == 0);
	});
}

TEST_CASE("ScopedTransactionStack.IsOnCurrentTransactionStack")
{
	AutoRTFM::Testing::Commit([]
	{
		int Outer = 0;

		AutoRTFM::Open([&]
		{
			// Without a stack start, unscoped transactions inherit the stack of the scoped transaction.
			AutoRTFM::StartTransaction();
			REQUIRE(AutoRTFM::IsOnCurrentTransactionStack(&Outer));
			AutoRTFM::AbortTransaction();

			AutoRTFM::ForTheRuntime::WithScopedTransactionStack([&]
			{
				AutoRTFM::StartTransaction();

				// Frames older than the stack start are not on the unscoped transaction's stack...
				REQUIRE(!AutoRTFM::IsOnCurrentTransactionStack(&Outer));

				// ... but frames newer than it are.
				REQUIRE(AutoRTFM::ETransactionStatus::Executing == AutoRTFM::Close([&]
				{
					int Inner = 0;
					REQUIRE(AutoRTFM::IsOnCurrentTransactionStack(&Inner));
				}));

				AutoRTFM::AbortTransaction();
			});

			// The stack start no longer applies once popped.
			AutoRTFM::StartTransaction();
			REQUIRE(AutoRTFM::IsOnCurrentTransactionStack(&Outer));
			AutoRTFM::AbortTransaction();
		});
	});
}

TEST_CASE("ScopedTransactionStack.DeferredTransactionKeepsPreviousStackStart")
{
	AutoRTFM::Testing::Commit([]
	{
		int Local = 0;

		AutoRTFM::Open([&]
		{
			AutoRTFM::StartTransaction(); // Outer unscoped transaction, deferred.

			AutoRTFM::ForTheRuntime::WithScopedTransactionStack([&]
			{
				AutoRTFM::StartTransaction(); // Inner unscoped transaction.
				REQUIRE(!AutoRTFM::IsOnCurrentTransactionStack(&Local));
				AutoRTFM::AbortTransaction();

				// Back in the outer unscoped transaction, which was started before the stack start.
				REQUIRE(AutoRTFM::IsOnCurrentTransactionStack(&Local));
			});

			AutoRTFM::AbortTransaction();
		});
	});
}

// VM -> C++ -> VM -> C++, with an unscoped transaction at each level of the VM.
TEST_CASE("ScopedTransactionStack.NestedTransactions")
{
	AutoRTFM::Testing::Commit([]
	{
		int Outer = 1;

		AutoRTFM::Open([&]
		{
			AutoRTFM::ForTheRuntime::WithScopedTransactionStack([&]
			{
				AutoRTFM::StartTransaction(); // T1

				REQUIRE(AutoRTFM::ETransactionStatus::Executing == AutoRTFM::Close([&]
				{
					int Middle = 1;

					AutoRTFM::Open([&]
					{
						AutoRTFM::ForTheRuntime::WithScopedTransactionStack([&]
						{
							AutoRTFM::StartTransaction(); // T2

							REQUIRE(AutoRTFM::ETransactionStatus::Executing == AutoRTFM::Close([&]
							{
								Outer = 2;
								Middle = 2;
							}));
							REQUIRE(!AutoRTFM::IsOnCurrentTransactionStack(&Outer));
							REQUIRE(!AutoRTFM::IsOnCurrentTransactionStack(&Middle));

							AutoRTFM::AbortTransaction(); // T2
						});
					});

					REQUIRE(Outer == 1);
					REQUIRE(Middle == 1);

					// In T1, Middle is on the transaction's stack, but Outer is not.
					REQUIRE(!AutoRTFM::IsOnCurrentTransactionStack(&Outer));
					REQUIRE(AutoRTFM::IsOnCurrentTransactionStack(&Middle));
					Outer = 3;
				}));

				REQUIRE(Outer == 3);
				AutoRTFM::AbortTransaction(); // T1
			});
		});

		REQUIRE(Outer == 1);
	});
}

// VM -> C++ -> VM -> C++, sharing a single transaction across the levels of the VM.
TEST_CASE("ScopedTransactionStack.NestedScopes")
{
	int Outer = 1;

	AutoRTFM::Testing::Abort([&]
	{
		AutoRTFM::Open([&]
		{
			AutoRTFM::ForTheRuntime::WithScopedTransactionStack([&]
			{
				REQUIRE(AutoRTFM::ETransactionStatus::Executing == AutoRTFM::Close([&]
				{
					int Middle = 1;

					AutoRTFM::Open([&]
					{
						AutoRTFM::ForTheRuntime::WithScopedTransactionStack([&]
						{
							REQUIRE(AutoRTFM::ETransactionStatus::Executing == AutoRTFM::Close([&]
							{
								Outer = 2;
								Middle = 2;
							}));
							REQUIRE(!AutoRTFM::IsOnCurrentTransactionStack(&Outer));
							REQUIRE(AutoRTFM::IsOnCurrentTransactionStack(&Middle));
						});
					});

					REQUIRE(Outer == 2);
					REQUIRE(Middle == 2);

					REQUIRE(!AutoRTFM::IsOnCurrentTransactionStack(&Outer));
					REQUIRE(AutoRTFM::IsOnCurrentTransactionStack(&Middle));
					Outer = 3;
				}));

				REQUIRE(Outer == 3);
				AutoRTFM::AbortTransaction();
			});
		});
	});

	REQUIRE(Outer == 1);
}

// A scoped transaction started within a stack start begins below it, so unscoped transactions started
// within that scoped transaction must use the scoped transaction's stack range, not the stack start.
TEST_CASE("ScopedTransactionStack.ScopedTransactionWithinUnscopedTransaction")
{
	AutoRTFM::Testing::Commit([]
	{
		AutoRTFM::Open([&]
		{
			AutoRTFM::ForTheRuntime::WithScopedTransactionStack([&]
			{
				REQUIRE(AutoRTFM::ETransactionStatus::Executing == AutoRTFM::Close([&]
				{
					int Local = 1;

					AutoRTFM::Testing::Commit([&]
					{
						AutoRTFM::Open([&]
						{
							AutoRTFM::StartTransaction();
							REQUIRE(!AutoRTFM::IsOnCurrentTransactionStack(&Local));
							REQUIRE(AutoRTFM::ETransactionStatus::Executing == AutoRTFM::Close([&] { Local = 2; }));
							AutoRTFM::AbortTransaction();
						});

						REQUIRE(Local == 1);
					});
				}));
			});
		});
	});
}
