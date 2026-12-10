// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "AutoRTFMTestUtils.h"
#include "Catch2Includes.h"
#include "Templates/RefCounting.h"
#include "ThreadSync.h"

#include <atomic>
#include <thread>
#include <vector>

namespace
{
	struct FRefCountedInt : public FRefCountedObject
	{
		explicit FRefCountedInt(int InValue, bool* InWasDestructed = nullptr) : Value(InValue), WasDestructed(InWasDestructed)
		{
			if (WasDestructed)
			{
				*WasDestructed = false;
			}
		}

		int Value;
		bool* WasDestructed;

		~FRefCountedInt()
		{
			if (WasDestructed)
			{
				*WasDestructed = true;
			}
		}
	};

	struct FRefCountedMixinInt : public TRefCountingMixin<FRefCountedMixinInt>
	{
		explicit FRefCountedMixinInt(int InValue, bool* InWasDestructed = nullptr) : Value(InValue), WasDestructed(InWasDestructed)
		{
			if (WasDestructed)
			{
				*WasDestructed = false;
			}
		}

		int Value;
		bool* WasDestructed;

		~FRefCountedMixinInt()
		{
			if (WasDestructed)
			{
				*WasDestructed = true;
			}
		}
	};

	struct FThreadSafeRefCountedInt : public FRefCountedObject
	{
		explicit FThreadSafeRefCountedInt(int InValue, bool* InWasDestructed = nullptr) : Value(InValue), WasDestructed(InWasDestructed)
		{
			if (WasDestructed)
			{
				*WasDestructed = false;
			}
		}

		int Value;
		bool* WasDestructed;

		~FThreadSafeRefCountedInt()
		{
			if (WasDestructed)
			{
				*WasDestructed = true;
			}
		}
	};

	struct FQueryableRefCountedInt : public UE::Private::FQueryableRefCountedObject
	{
		explicit FQueryableRefCountedInt(int InValue, bool* InWasDestructed = nullptr) : Value(InValue), WasDestructed(InWasDestructed)
		{
			if (WasDestructed)
			{
				*WasDestructed = false;
			}
		}

		int Value;
		bool* WasDestructed;

		~FQueryableRefCountedInt()
		{
			if (WasDestructed)
			{
				*WasDestructed = true;
			}
		}
	};

	// Counts destruction so tests can verify that the object is deleted exactly once.
	struct FQueryableRefCountedDestructionCounter : public UE::Private::FQueryableRefCountedObject
	{
		explicit FQueryableRefCountedDestructionCounter(int& InNumDestructions) : NumDestructions(InNumDestructions)
		{
		}

		~FQueryableRefCountedDestructionCounter()
		{
			++NumDestructions;
		}

		int& NumDestructions;
	};

	// Making the deferred count atomic must preserve the size of TAtomicRefCount.
	static_assert(sizeof(UE::Private::TAtomicRefCount<uint32>) == 2 * sizeof(uint32));

	// Returns the transactional refcount, which excludes pending releases from all threads.
	uint32 GetRefCountInTransaction(const FQueryableRefCountedDestructionCounter* Object)
	{
		uint32 RefCount = 0;
		AutoRTFM::Testing::Commit([&]
		{
			RefCount = Object->GetRefCount();
		});
		return RefCount;
	}
}

TEMPLATE_TEST_CASE("CheckRefCounts", "[RefCountPtr]", FQueryableRefCountedInt)
{
	// Refcounts should be correct outside of a transaction.
	SECTION("Non-transactional refcounts should be accurate")
	{
		TestType* Ptr = new TestType(42);

		REQUIRE(Ptr->GetRefCount() == 0);
		REQUIRE(Ptr->AddRef() == 1);
		REQUIRE(Ptr->GetRefCount() == 1);
		REQUIRE(Ptr->AddRef() == 2);
		REQUIRE(Ptr->GetRefCount() == 2);
		REQUIRE(Ptr->Release() == 1);
		REQUIRE(Ptr->GetRefCount() == 1);
		REQUIRE(Ptr->AddRef() == 2);
		REQUIRE(Ptr->GetRefCount() == 2);
		REQUIRE(Ptr->Release() == 1);
		REQUIRE(Ptr->GetRefCount() == 1);
		REQUIRE(Ptr->Release() == 0);

		// Ptr is dead
	}

	// Refcounts can be inflated inside a transaction, since releases are deferred.
	SECTION("Transactional refcounts should represent a lower bound")
	{
		AutoRTFM::Testing::Commit([]
		{
			TestType* Ptr = new TestType(42);

			REQUIRE(Ptr->GetRefCount() == 0);
			REQUIRE(Ptr->AddRef() == 1);
			REQUIRE(Ptr->GetRefCount() == 1);
			REQUIRE(Ptr->AddRef() == 2);
			REQUIRE(Ptr->GetRefCount() == 2);
			REQUIRE(Ptr->Release() == 1);
			REQUIRE(Ptr->GetRefCount() == 1);
			REQUIRE(Ptr->AddRef() == 2);
			REQUIRE(Ptr->GetRefCount() == 2);
			REQUIRE(Ptr->Release() == 1);
			REQUIRE(Ptr->GetRefCount() == 1);
			REQUIRE(Ptr->Release() == 0);

			// Ptr is dead
		});
	}
}

TEMPLATE_TEST_CASE("CheckRefCountsToDeprecate", "[RefCountPtr]", FRefCountedInt, FRefCountedMixinInt, FThreadSafeRefCountedInt)
{
	// Refcounts should be correct outside of a transaction.
	SECTION("Non-transactional refcounts should be accurate")
	{
		bool bWasDestructed = false;

		{
			TestType* Ptr = new TestType(42, &bWasDestructed);

			Ptr->AddRef();
			Ptr->AddRef();
			Ptr->Release();
			Ptr->AddRef();
			Ptr->Release();

			REQUIRE(!bWasDestructed);
			Ptr->Release();

			// We aren't in a transaction so we will have destructed the reference already!
			REQUIRE(bWasDestructed);
		}

		REQUIRE(bWasDestructed);
	}

	// Refcounts can be inflated inside a transaction, since releases are deferred.
	SECTION("Transactional refcounts should represent a lower bound")
	{
		bool bWasDestructed = false;

		AutoRTFM::Testing::Commit([&]
		{
			TestType* Ptr = new TestType(42, &bWasDestructed);

			Ptr->AddRef();
			Ptr->AddRef();
			Ptr->Release();
			Ptr->AddRef();
			Ptr->Release();
			Ptr->Release();
			REQUIRE(!bWasDestructed);
		});

		REQUIRE(bWasDestructed);
	}
}

TEMPLATE_TEST_CASE("PreviouslyAllocated", "[RefCountPtr]", FRefCountedInt, FRefCountedMixinInt, FThreadSafeRefCountedInt, FQueryableRefCountedInt)
{
	SECTION("Using new T()")
	{
		bool bWasDestructed = false;

		{
			TRefCountPtr<TestType> Foo(new TestType(42, &bWasDestructed));

			AutoRTFM::Testing::Commit([&]
			{
				// Make a copy to bump the reference count.
				TRefCountPtr<TestType> Copy = Foo;
				Copy->Value = 13;
			});

			REQUIRE(Foo->Value == 13);
			REQUIRE(!bWasDestructed);
		}

		REQUIRE(bWasDestructed);
	}

	SECTION("Using MakeRefCount<T>")
	{
		bool bWasDestructed = false;

		{
			TRefCountPtr<TestType> Foo = MakeRefCount<TestType>(42, &bWasDestructed);

			AutoRTFM::Testing::Commit([&]
			{
				// Make a copy to bump the reference count.
				TRefCountPtr<TestType> Copy = Foo;
				Copy->Value = 13;
			});

			REQUIRE(Foo->Value == 13);
			REQUIRE(!bWasDestructed);
		}

		REQUIRE(bWasDestructed);
	}
}

TEMPLATE_TEST_CASE("AbortWithPreviouslyAllocated", "[RefCountPtr]", FRefCountedInt, FRefCountedMixinInt, FThreadSafeRefCountedInt, FQueryableRefCountedInt)
{
	SECTION("Using new T()")
	{
		bool bWasDestructed = false;

		{
			TRefCountPtr<TestType> Foo(new TestType(42, &bWasDestructed));

			AutoRTFM::Testing::Abort([&]
			{
				// Make a copy to bump the reference count.
				TRefCountPtr<TestType> Copy = Foo;
				Copy->Value = 13;

				AutoRTFM::AbortTransaction();
			});

			REQUIRE(Foo->Value == 42);
			REQUIRE(!bWasDestructed);
		}

		REQUIRE(bWasDestructed);
	}

	SECTION("Using MakeRefCount<T>")
	{
		bool bWasDestructed = false;

		{
			TRefCountPtr<TestType> Foo = MakeRefCount<TestType>(42, &bWasDestructed);

			AutoRTFM::Testing::Abort([&]
			{
				// Make a copy to bump the reference count.
				TRefCountPtr<TestType> Copy = Foo;
				Copy->Value = 13;

				AutoRTFM::AbortTransaction();
			});

			REQUIRE(Foo->Value == 42);
			REQUIRE(!bWasDestructed);
		}

		REQUIRE(bWasDestructed);
	}
}

TEMPLATE_TEST_CASE("AbortWithNewlyAllocated", "[RefCountPtr]", FRefCountedInt, FRefCountedMixinInt, FThreadSafeRefCountedInt, FQueryableRefCountedInt)
{
	int Result = 42;

	SECTION("Using new T()")
	{
		AutoRTFM::Testing::Abort([&]
		{
			TRefCountPtr<TestType> Foo(new TestType(42));
			Result = Foo->Value;
			AutoRTFM::AbortTransaction();
		});
	}

	SECTION("Using new T() and a copy")
	{
		AutoRTFM::Testing::Abort([&]
		{
			TRefCountPtr<TestType> Foo(new TestType(42));
			TRefCountPtr<TestType> Copy = Foo;
			Result = Copy->Value;
			AutoRTFM::AbortTransaction();
		});
	}

	SECTION("Using MakeRefCount<T>")
	{
		AutoRTFM::Testing::Abort([&]
		{
			TRefCountPtr<TestType> Foo = MakeRefCount<TestType>(42);
			Result = Foo->Value;
			AutoRTFM::AbortTransaction();
		});
	}

	SECTION("Using MakeRefCount<T> and a copy")
	{
		AutoRTFM::Testing::Abort([&]
		{
			TRefCountPtr<TestType> Foo = MakeRefCount<TestType>(42);
			TRefCountPtr<TestType> Copy = Foo;
			Result = Copy->Value;
			AutoRTFM::AbortTransaction();
		});
	}

	REQUIRE(Result == 42);
}

TEMPLATE_TEST_CASE("OnCommitCapturingRefCountPtr", "[RefCountPtr]", FRefCountedInt, FRefCountedMixinInt, FThreadSafeRefCountedInt, FQueryableRefCountedInt)
{
	TRefCountPtr<TestType> Foo = MakeRefCount<TestType>(42);

	SECTION("Committing")
	{
		AutoRTFM::Testing::Commit([&]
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
		AutoRTFM::Testing::Abort([&]
		{
			AutoRTFM::OnCommit([Foo]
			{
				Foo->Value = 13;
			});
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Foo->Value == 42);
	}
}

TEMPLATE_TEST_CASE("OnAbortCapturingRefCountPtr", "[RefCountPtr]", FRefCountedInt, FRefCountedMixinInt, FThreadSafeRefCountedInt, FQueryableRefCountedInt)
{
	TRefCountPtr<TestType> Foo = MakeRefCount<TestType>(42);

	SECTION("Committing")
	{
		AutoRTFM::Testing::Commit([&]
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
		AutoRTFM::Testing::Abort([&]
		{
			AutoRTFM::OnAbort([Foo]
			{
				Foo->Value = 13;
			});
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Foo->Value == 13);
	}
}

// Check for lost updates while workers defer releases on one object, then commit or abort.
// Compare the transactional refcount with the expected value before and after the transactions finish.
TEST_CASE("RefCountPtr.ConcurrentTransactionalReleaseNoLostUpdates", "[RefCountPtr]")
{
	// Disable retries so each worker pauses exactly once for the main thread's refcount check.
	AUTORTFM_SCOPED_DISABLE_RETRY();

	constexpr int NumRounds = 50;
	constexpr int NumThreads = 16;
	constexpr uint32 NumReleasesPerThread = 1024;
	constexpr uint32 NumWorkerRefs = NumThreads * NumReleasesPerThread;

	struct FMismatch
	{
		bool bFound = false;
		int Round = 0;
		const char* Phase = "";
		uint32 RefCount = 0;
		uint32 Expected = 0;
	};

	int NumDestructions = 0;
	TRefCountPtr<FQueryableRefCountedDestructionCounter> Shared = new FQueryableRefCountedDestructionCounter(NumDestructions);
	const FQueryableRefCountedDestructionCounter* Object = Shared.GetReference();

	FMismatch Mismatch;
	auto CheckRefCount = [&Mismatch](int Round, const char* Phase, uint32 RefCount, uint32 Expected)
	{
		if (!Mismatch.bFound && RefCount != Expected)
		{
			Mismatch = FMismatch{true, Round, Phase, RefCount, Expected};
		}
	};

	std::atomic<bool> bTimedOut = false;
	for (int Round = 0; Round < NumRounds && !Mismatch.bFound; ++Round)
	{
		const bool bAbort = (Round % 3) == 2;

		// Give each worker the references its transaction releases.
		for (uint32 Index = 0; Index < NumWorkerRefs; ++Index)
		{
			Object->AddRef();
		}

		AutoRTFMTestUtils::FThreadCounter NumReady;
		AutoRTFMTestUtils::FThreadCounter NumParked;
		AutoRTFMTestUtils::FThreadCounter Resume;

		std::vector<std::thread> Threads;
		Threads.reserve(NumThreads);
		for (int ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
		{
			Threads.emplace_back([&] AUTORTFM_OPEN
			{
				// Start together so the deferred releases overlap.
				NumReady.Arrive();
				if (!NumReady.WaitAtLeast(NumThreads))
				{
					bTimedOut = true;
				}

				AutoRTFM::Transact([&]
				{
					for (uint32 Index = 0; Index < NumReleasesPerThread; ++Index)
					{
						Object->Release();
					}

					AutoRTFM::Open([&]
					{
						NumParked.Arrive();
						if (!Resume.WaitAtLeast(1))
						{
							bTimedOut = true;
						}
					});

					if (bAbort)
					{
						AutoRTFM::AbortTransaction();
					}
				});
			});
		}

		if (!NumParked.WaitAtLeast(NumThreads))
		{
			bTimedOut = true;
		}

		// Check the count after concurrent increments, before any deferred release is committed or aborted.
		CheckRefCount(Round, "while every worker's releases are deferred", GetRefCountInTransaction(Object), 1);

		// Resume the workers to test concurrent decrements.
		Resume.Arrive();
		for (std::thread& Thread : Threads)
		{
			Thread.join();
		}

		CheckRefCount(Round, bAbort ? "after the workers aborted" : "after the workers committed", GetRefCountInTransaction(Object),
			bAbort ? 1 + NumWorkerRefs : 1);

		if (bAbort)
		{
			for (uint32 Index = 0; Index < NumWorkerRefs; ++Index)
			{
				Object->Release();
			}
		}
	}

	REQUIRE(!bTimedOut);
	CATCH_INFO("Round " << Mismatch.Round << ", " << Mismatch.Phase << ": refcount " << Mismatch.RefCount << ", expected " << Mismatch.Expected);
	REQUIRE(!Mismatch.bFound);

	Shared.SafeRelease();
	REQUIRE(NumDestructions == 1);
}

// Stress concurrent transactional reference copies and releases, with both commits and aborts.
// After the workers finish, check the exact values returned by GetRefCount, AddRef and Release.
TEST_CASE("RefCountPtr.ConcurrentTransactionalRelease", "[RefCountPtr]")
{
	constexpr int NumThreads = 16;
	constexpr int NumTransactions = 2000;
	constexpr int NumCopiesPerTransaction = 64;

	int NumDestructions = 0;
	TRefCountPtr<FQueryableRefCountedDestructionCounter> Shared = new FQueryableRefCountedDestructionCounter(NumDestructions);
	const FQueryableRefCountedDestructionCounter* Object = Shared.GetReference();

	AutoRTFMTestUtils::FThreadCounter NumReady;
	std::atomic<bool> bTimedOut = false;

	std::vector<std::thread> Threads;
	Threads.reserve(NumThreads);
	for (int ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
	{
		Threads.emplace_back([&] AUTORTFM_OPEN
		{
			// Start together so the transactions overlap.
			NumReady.Arrive();
			if (!NumReady.WaitAtLeast(NumThreads))
			{
				bTimedOut = true;
			}

			for (int Transaction = 0; Transaction < NumTransactions; ++Transaction)
			{
				const bool bAbort = (Transaction % 3) == 2;
				AutoRTFM::Transact([&]
				{
					for (int Copy = 0; Copy < NumCopiesPerTransaction; ++Copy)
					{
						TRefCountPtr<FQueryableRefCountedDestructionCounter> Local = Shared;
					}

					if (bAbort)
					{
						AutoRTFM::AbortTransaction();
					}
				});
			}
		});
	}

	for (std::thread& Thread : Threads)
	{
		Thread.join();
	}

	REQUIRE(!bTimedOut);

	uint32 RefCount = 0;
	uint32 AddRefResult = 0;
	uint32 ReleaseResult = 0;
	AutoRTFM::Testing::Commit([&]
	{
		RefCount = Object->GetRefCount();
		AddRefResult = Object->AddRef();
		ReleaseResult = Object->Release();
	});
	REQUIRE(RefCount == 1);
	REQUIRE(AddRefResult == 2);
	REQUIRE(ReleaseResult == 1);

	// Also check the nontransactional count, which does not subtract deferred releases.
	REQUIRE(Object->GetRefCount() == 1);

	Shared.SafeRelease();
	REQUIRE(NumDestructions == 1);
}

// Other transactions see a pending release before it commits. Abort restores the count; commit applies the release.
TEST_CASE("RefCountPtr.OtherTransactionReleaseIsVisible", "[RefCountPtr]")
{
	// Disable retries so the worker pauses exactly once for the main thread's refcount check.
	AUTORTFM_SCOPED_DISABLE_RETRY();

	// Shared plus two extra references.
	constexpr uint32 BaseRefCount = 3;

	int NumDestructions = 0;
	TRefCountPtr<FQueryableRefCountedDestructionCounter> Shared = new FQueryableRefCountedDestructionCounter(NumDestructions);
	const FQueryableRefCountedDestructionCounter* Object = Shared.GetReference();
	Object->AddRef();
	Object->AddRef();

	for (const bool bWorkerAborts : {true, false})
	{
		// 1: the worker's release is deferred. 2: the main thread has checked the refcount.
		AutoRTFMTestUtils::FThreadCounter Step;
		bool bWorkerRendezvous = false;

		std::thread Worker([&] AUTORTFM_OPEN
		{
			AutoRTFM::Transact([&]
			{
				Object->Release();

				AutoRTFM::Open([&]
				{
					Step.Reach(1);
					bWorkerRendezvous = Step.WaitAtLeast(2);
				});

				if (bWorkerAborts)
				{
					AutoRTFM::AbortTransaction();
				}
			});
		});

		const bool bMainRendezvous = Step.WaitAtLeast(1);

		uint32 RefCount = 0;
		uint32 AddRefResult = 0;
		uint32 ReleaseResult = 0;
		AutoRTFM::Testing::Commit([&]
		{
			RefCount = Object->GetRefCount();
			AddRefResult = Object->AddRef();
			ReleaseResult = Object->Release();
		});
		const uint32 RefCountOutside = Object->GetRefCount();

		Step.Reach(2);
		Worker.join();

		REQUIRE(bMainRendezvous);
		REQUIRE(bWorkerRendezvous);
		REQUIRE(RefCount == BaseRefCount - 1);
		REQUIRE(AddRefResult == BaseRefCount);
		REQUIRE(ReleaseResult == BaseRefCount - 1);
		REQUIRE(RefCountOutside == BaseRefCount);
		REQUIRE(GetRefCountInTransaction(Object) == (bWorkerAborts ? BaseRefCount : BaseRefCount - 1));
	}

	// The committed worker released one of the two extra references; release the other.
	Object->Release();

	Shared.SafeRelease();
	REQUIRE(NumDestructions == 1);
}

// Abort cancels deferred releases; commit applies them.
TEST_CASE("RefCountPtr.DeferredCountBalancesOnAbortAndCommit", "[RefCountPtr]")
{
	constexpr uint32 NumReleases = 16;

	int NumDestructions = 0;
	TRefCountPtr<FQueryableRefCountedDestructionCounter> Shared = new FQueryableRefCountedDestructionCounter(NumDestructions);
	const FQueryableRefCountedDestructionCounter* Object = Shared.GetReference();
	for (uint32 Index = 0; Index < NumReleases; ++Index)
	{
		Object->AddRef();
	}

	AutoRTFM::Testing::Abort([&]
	{
		for (uint32 Index = 0; Index < NumReleases; ++Index)
		{
			Object->Release();
		}
		AutoRTFM::AbortTransaction();
	});
	REQUIRE(GetRefCountInTransaction(Object) == 1 + NumReleases);

	AutoRTFM::Testing::Commit([&]
	{
		for (uint32 Index = 0; Index < NumReleases; ++Index)
		{
			Object->Release();
		}
	});
	REQUIRE(GetRefCountInTransaction(Object) == 1);
	REQUIRE(Object->GetRefCount() == 1);

	Shared.SafeRelease();
	REQUIRE(NumDestructions == 1);
}
