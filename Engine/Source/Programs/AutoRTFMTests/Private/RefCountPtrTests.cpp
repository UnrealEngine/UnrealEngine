// Copyright Epic Games, Inc. All Rights Reserved.

#include "Catch2Includes.h"
#include <AutoRTFM/AutoRTFM.h>
#include "Templates/RefCounting.h"

namespace
{
	struct RefCountedInt : public FRefCountBase
	{
		RefCountedInt(int InValue) : Value(InValue) {}
		int Value;
	};
}

TEST_CASE("RefCountPtr.PreviouslyAllocated")
{
	SECTION("Using new T()")
	{
		TRefCountPtr<RefCountedInt> Foo(new RefCountedInt(42));

		AutoRTFM::Commit([&]
		{
			// Make a copy to bump the reference count.
			TRefCountPtr<RefCountedInt> Copy = Foo;
			Copy->Value = 13;
		});

		REQUIRE(Foo->Value == 13);
		REQUIRE(Foo.GetRefCount() == 1);
	}

	SECTION("Using MakeRefCount<T>")
	{
		TRefCountPtr<RefCountedInt> Foo = MakeRefCount<RefCountedInt>(42);

		AutoRTFM::Commit([&]
		{
			// Make a copy to bump the reference count.
			TRefCountPtr<RefCountedInt> Copy = Foo;
			Copy->Value = 13;
		});

		REQUIRE(Foo->Value == 13);
		REQUIRE(Foo.GetRefCount() == 1);
	}
}

TEST_CASE("RefCountPtr.AbortWithPreviouslyAllocated")
{
	SECTION("Using new T()")
	{
		TRefCountPtr<RefCountedInt> Foo(new RefCountedInt(42));

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			// Make a copy to bump the reference count.
			TRefCountPtr<RefCountedInt> Copy = Foo;
			Copy->Value = 13;

			AutoRTFM::AbortTransaction();
		}));

		REQUIRE(Foo->Value == 42);
		REQUIRE(Foo.GetRefCount() == 1);
	}

	SECTION("Using MakeRefCount<T>")
	{
		TRefCountPtr<RefCountedInt> Foo = MakeRefCount<RefCountedInt>(42);

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			// Make a copy to bump the reference count.
			TRefCountPtr<RefCountedInt> Copy = Foo;
			Copy->Value = 13;

			AutoRTFM::AbortTransaction();
		}));

		REQUIRE(Foo->Value == 42);
		REQUIRE(Foo.GetRefCount() == 1);
	}
}

TEST_CASE("RefCountPtr.AbortWithNewlyAllocated")
{
	int Result = 42;

	SECTION("Using new T()")
	{
		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			TRefCountPtr<RefCountedInt> Foo(new RefCountedInt(42));
			Result = Foo->Value;
			AutoRTFM::AbortTransaction();
		}));
	}

	SECTION("Using new T() and a copy")
	{
		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			TRefCountPtr<RefCountedInt> Foo(new RefCountedInt(42));
			TRefCountPtr<RefCountedInt> Copy = Foo;
			Result = Copy->Value;
			AutoRTFM::AbortTransaction();
		}));
	}

	SECTION("Using MakeRefCount<T>")
	{
		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			TRefCountPtr<RefCountedInt> Foo = MakeRefCount<RefCountedInt>(42);
			Result = Foo->Value;
			AutoRTFM::AbortTransaction();
		}));
	}

	SECTION("Using MakeRefCount<T> and a copy")
	{
		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			TRefCountPtr<RefCountedInt> Foo = MakeRefCount<RefCountedInt>(42);
			TRefCountPtr<RefCountedInt> Copy = Foo;
			Result = Copy->Value;
			AutoRTFM::AbortTransaction();
		}));
	}

	REQUIRE(Result == 42);
}

TEST_CASE("RefCountPtr.OnCommitCapturingRefCountPtr")
{
	TRefCountPtr<RefCountedInt> Foo = MakeRefCount<RefCountedInt>(42);

	SECTION("Committing")
	{
		AutoRTFM::Commit([&]
		{
			AutoRTFM::OnCommit([Foo]
			{
				Foo->Value = 13;
			});
		});

		REQUIRE(Foo->Value == 13);
	}

	SECTION("Aborting")
	{
		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			AutoRTFM::OnCommit([Foo]
			{
				Foo->Value = 13;
			});
			AutoRTFM::AbortTransaction();
		}));

		REQUIRE(Foo->Value == 42);
	}
}

TEST_CASE("RefCountPtr.OnAbortCapturingRefCountPtr")
{
	TRefCountPtr<RefCountedInt> Foo = MakeRefCount<RefCountedInt>(42);

	SECTION("Committing")
	{
		AutoRTFM::Commit([&]
		{
			AutoRTFM::OnAbort([Foo]
			{
				Foo->Value = 13;
			});
		});

		// The test harness can decide to abort transactions if `ShouldRetryNonNestedTransactions` is set.
		REQUIRE((Foo->Value == 42 || AutoRTFM::ForTheRuntime::ShouldRetryNonNestedTransactions()));
	}

	SECTION("Aborting")
	{
		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			AutoRTFM::OnAbort([Foo]
			{
				Foo->Value = 13;
			});
			AutoRTFM::AbortTransaction();
		}));

		REQUIRE(Foo->Value == 13);
	}
}