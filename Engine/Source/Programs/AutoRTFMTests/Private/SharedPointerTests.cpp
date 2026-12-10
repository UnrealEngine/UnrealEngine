// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "Catch2Includes.h"
#include "HAL/UnrealMemory.h"
#include "Templates/SharedPointer.h"

TEST_CASE("SharedPointer.PreviouslyAllocated")
{
	TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(42));

	AutoRTFM::Testing::Commit([&]
		{
			// Make a copy to bump the reference count.
			TSharedPtr<int, ESPMode::ThreadSafe> Copy = Foo;

			*Copy = 13;
		});

	REQUIRE(13 == *Foo);
	REQUIRE(1 == Foo.GetSharedReferenceCount());
}

TEST_CASE("SharedPointer.AbortWithPreviouslyAllocated")
{
	TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(42));

	REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			// Make a copy to bump the reference count.
			TSharedPtr<int, ESPMode::ThreadSafe> Copy = Foo;

			*Copy = 13;

			AutoRTFM::AbortTransaction();
		}));

	REQUIRE(42 == *Foo);
	REQUIRE(1 == Foo.GetSharedReferenceCount());
}

TEST_CASE("SharedPointer.NewlyAllocated")
{
	int Copy = 42;

	AutoRTFM::Testing::Commit([&]
		{
			TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(13));

			Copy = *Foo;
		});

	REQUIRE(13 == Copy);
}

TEST_CASE("SharedPointer.AbortWithNewlyAllocated")
{
	int Result = 42;

	REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(13));
			TSharedPtr<int, ESPMode::ThreadSafe> Copy = Foo;
			Result = *Copy;
			AutoRTFM::AbortTransaction();
		}));

	REQUIRE(42 == Result);
}

TEST_CASE("SharedPointer.NestedTransactionWithPreviouslyAllocated")
{
	TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(42));

	AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::Testing::Commit([&]
				{
					// Make a copy to bump the reference count.
					TSharedPtr<int, ESPMode::ThreadSafe> Copy = Foo;

					*Copy = 13;
				});
		});

	REQUIRE(13 == *Foo);
	REQUIRE(1 == Foo.GetSharedReferenceCount());
}

TEST_CASE("SharedPointer.AbortNestedTransactionWithPreviouslyAllocated")
{
	TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(42));

	AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
				{
					// Make a copy to bump the reference count.
					TSharedPtr<int, ESPMode::ThreadSafe> Copy = Foo;

					*Copy = 13;

					AutoRTFM::AbortTransaction();
				}));
		});

	REQUIRE(42 == *Foo);
	REQUIRE(1 == Foo.GetSharedReferenceCount());
}

TEST_CASE("SharedPointer.NestedTransactionWithNewlyAllocated")
{
	int Result = 42;

	AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::Testing::Commit([&]
				{
					TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(13));
					TSharedPtr<int, ESPMode::ThreadSafe> Copy = Foo;
					Result = *Copy;
				});
		});

	REQUIRE(13 == Result);
}

TEST_CASE("SharedPointer.AbortNestedTransactionWithNewlyAllocated")
{
	int Result = 42;

	AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
				{
					TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(13));
					TSharedPtr<int, ESPMode::ThreadSafe> Copy = Foo;
					Result = *Copy;
					AutoRTFM::AbortTransaction();
				}));
		});

	REQUIRE(42 == Result);
}

template<typename T> FORCENOINLINE void* MakeMemoryForT()
{
	return FMemory::Malloc(sizeof(T));
}

TEST_CASE("SharedPointer.NestedTransactionWithPlacementNewlyAllocated")
{
	int Result = 42;

	AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::Testing::Commit([&]
				{
					using Ptr = TSharedPtr<int, ESPMode::ThreadSafe>;
					void* const Memory = MakeMemoryForT<Ptr>();
					Ptr* const Foo = new (Memory) Ptr(new int(13));
					Ptr Copy = *Foo;
					Result = *Copy;
					reinterpret_cast<Ptr*>(Foo)->~Ptr();
					FMemory::Free(Memory);
				});
		});

	REQUIRE(13 == Result);
}

TEST_CASE("SharedPointer.AbortNestedTransactionWithPlacementNewlyAllocated")
{
	int Result = 42;

	AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
				{
					void* const Memory = MakeMemoryForT<TSharedPtr<int, ESPMode::ThreadSafe>>();
					TSharedPtr<int, ESPMode::ThreadSafe>* const Foo = new (Memory) TSharedPtr<int, ESPMode::ThreadSafe>(new int(13));
					TSharedPtr<int, ESPMode::ThreadSafe> Copy = *Foo;
					Result = *Copy;
					AutoRTFM::AbortTransaction();
				}));
		});

	REQUIRE(42 == Result);
}

TEST_CASE("SharedPointer.OnCommitCapturesSharedPtr")
{
	AutoRTFM::Transact([&]
	{
		TSharedPtr<int> Shared{new int};
		AutoRTFM::OnCommit([Shared] {});
		AutoRTFM::AbortTransaction();
	});
}

TEST_CASE("SharedPointer.OnCommitCapturesWeakPtr")
{
	AutoRTFM::Transact([&]
	{
		TSharedPtr<int> Shared{new int};
		TWeakPtr<int> Weak{Shared};
		AutoRTFM::OnCommit([Weak] {});
		AutoRTFM::AbortTransaction();
	});
}

TEST_CASE("SharedPointer.OnAbortCapturesSharedPtr")
{
	AutoRTFM::Transact([&]
	{
		TSharedPtr<int> Shared{new int};
		AutoRTFM::OnAbort([Shared] {});
		AutoRTFM::AbortTransaction();
	});
}

TEST_CASE("SharedPointer.OnAbortCapturesWeakPtr")
{
	AutoRTFM::Transact([&]
	{
		TSharedPtr<int> Shared{new int};
		TWeakPtr<int> Weak{Shared};
		AutoRTFM::OnAbort([Weak] {});
		AutoRTFM::AbortTransaction();
	});
}

TEST_CASE("SharedPointer.ReturnFromOpen")
{
	AutoRTFM::Transact([&]
	{
		TSharedPtr<int> Shared = AutoRTFM::Open([]
		{
			return TSharedPtr<int>{new int(42)};
		});

		REQUIRE(*Shared == 42);
	});
}

TEST_CASE("SharedPointer.TryReleaseUnique")
{
	SECTION("Unique")
	{
		TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(42));
		int* Object = Foo.Get();

		TSharedPtr<int, ESPMode::ThreadSafe> Released = Foo.TryReleaseUnique();

		REQUIRE(!Foo.IsValid());
		REQUIRE(Object == Released.Get());
		REQUIRE(1 == Released.GetSharedReferenceCount());
	}

	SECTION("UniqueWithWeakReference")
	{
		TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(42));
		TWeakPtr<int, ESPMode::ThreadSafe> Weak = Foo;

		TSharedPtr<int, ESPMode::ThreadSafe> Released = Foo.TryReleaseUnique();

		REQUIRE(!Released.IsValid());
		REQUIRE(1 == Foo.GetSharedReferenceCount());

		Weak.Reset();

		Released = Foo.TryReleaseUnique();

		REQUIRE(!Foo.IsValid());
		REQUIRE(Released.IsValid());
	}

	SECTION("SharedFromThis")
	{
		struct FSharedFromThis : TSharedFromThis<FSharedFromThis, ESPMode::ThreadSafe>
		{
		};

		TSharedPtr<FSharedFromThis, ESPMode::ThreadSafe> Foo = MakeShared<FSharedFromThis, ESPMode::ThreadSafe>();

		TSharedPtr<FSharedFromThis, ESPMode::ThreadSafe> Released = Foo.TryReleaseUnique();

		REQUIRE(!Released.IsValid());
		REQUIRE(Foo.IsValid());
	}

	SECTION("Shared")
	{
		TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(42));
		TSharedPtr<int, ESPMode::ThreadSafe> Copy = Foo;

		TSharedPtr<int, ESPMode::ThreadSafe> Released = Foo.TryReleaseUnique();

		REQUIRE(!Released.IsValid());
		REQUIRE(Foo.Get() == Copy.Get());
		REQUIRE(2 == Foo.GetSharedReferenceCount());
	}

	SECTION("Null")
	{
		TSharedPtr<int, ESPMode::ThreadSafe> Foo;

		TSharedPtr<int, ESPMode::ThreadSafe> Released = Foo.TryReleaseUnique();

		REQUIRE(!Foo.IsValid());
		REQUIRE(!Released.IsValid());
	}

	SECTION("NotThreadSafe")
	{
		TSharedPtr<int, ESPMode::NotThreadSafe> Foo(new int(42));
		TSharedPtr<int, ESPMode::NotThreadSafe> Copy = Foo;

		REQUIRE(!Foo.TryReleaseUnique().IsValid());
		REQUIRE(2 == Foo.GetSharedReferenceCount());

		Copy.Reset();

		TSharedPtr<int, ESPMode::NotThreadSafe> Released = Foo.TryReleaseUnique();

		REQUIRE(!Foo.IsValid());
		REQUIRE(Released.IsValid());
	}
}

TEST_CASE("SharedPointer.TryReleaseUniqueInTransaction")
{
	TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(42));
	TSharedPtr<int, ESPMode::ThreadSafe> Released;

	AutoRTFM::Testing::Commit([&]
		{
			Released = Foo.TryReleaseUnique();
		});

	REQUIRE(!Foo.IsValid());
	REQUIRE(42 == *Released);
	REQUIRE(1 == Released.GetSharedReferenceCount());
}

TEST_CASE("SharedPointer.AbortTryReleaseUniqueInTransaction")
{
	TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(42));
	TSharedPtr<int, ESPMode::ThreadSafe> Released;

	REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			Released = Foo.TryReleaseUnique();

			AutoRTFM::AbortTransaction();
		}));

	REQUIRE(!Released.IsValid());
	REQUIRE(42 == *Foo);
	REQUIRE(1 == Foo.GetSharedReferenceCount());
}

TEST_CASE("SharedPointer.TryReleaseUniqueAfterReleaseInTransaction")
{
	TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(42));
	TSharedPtr<int, ESPMode::ThreadSafe> Copy = Foo;
	TSharedPtr<int, ESPMode::ThreadSafe> Released;

	AutoRTFM::Testing::Commit([&]
		{
			// The release of Copy is deferred until commit, so Foo is not yet unique.
			Copy.Reset();
			Released = Foo.TryReleaseUnique();
		});

	REQUIRE(!Released.IsValid());
	REQUIRE(42 == *Foo);
	REQUIRE(1 == Foo.GetSharedReferenceCount());
}

TEST_CASE("SharedPointer.TryReleaseUniqueAfterWeakReleaseInTransaction")
{
	TSharedPtr<int, ESPMode::ThreadSafe> Foo(new int(42));
	TWeakPtr<int, ESPMode::ThreadSafe> Weak = Foo;
	TSharedPtr<int, ESPMode::ThreadSafe> Released;

	AutoRTFM::Testing::Commit([&]
		{
			// The release of Weak is deferred until commit, so Foo is not yet exclusively owned.
			Weak.Reset();
			Released = Foo.TryReleaseUnique();
		});

	REQUIRE(!Released.IsValid());
	REQUIRE(42 == *Foo);

	Released = Foo.TryReleaseUnique();

	REQUIRE(!Foo.IsValid());
	REQUIRE(42 == *Released);
}

TEST_CASE("SharedReference.ReturnFromOpen")
{
	AutoRTFM::Transact([&]
	{
		TSharedRef<int> Shared = AutoRTFM::Open([]
		{
			return MakeShared<int>(42);
		});

		REQUIRE(*Shared == 42);
	});
}

TEST_CASE("WeakPointer.ReturnFromOpen")
{
	AutoRTFM::Transact([&]
	{
		TSharedPtr<int> Shared = TSharedPtr<int>{new int(42)};
		TWeakPtr<int> Weak = AutoRTFM::Open([&]
		{
			return TWeakPtr<int>{Shared};
		});

		REQUIRE(*Weak.Pin() == 42);
	});
}

TEST_CASE("SharedPointer.WeakPinCommitAndAbort")
{
	TSharedPtr<int, ESPMode::ThreadSafe> Shared(new int(42));
	TWeakPtr<int, ESPMode::ThreadSafe> Weak(Shared);

	AutoRTFM::Testing::Commit([&]
		{
			TSharedPtr<int, ESPMode::ThreadSafe> Pinned = Weak.Pin();
			REQUIRE(Pinned.IsValid());
			REQUIRE(*Pinned == 42);
			REQUIRE(Pinned.GetSharedReferenceCount() == 2);
		});

	REQUIRE(Shared.GetSharedReferenceCount() == 1);

	REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			TSharedPtr<int, ESPMode::ThreadSafe> Pinned = Weak.Pin();
			REQUIRE(Pinned.IsValid());
			REQUIRE(Pinned.GetSharedReferenceCount() == 2);
			AutoRTFM::AbortTransaction();
		}));

	REQUIRE(Shared.GetSharedReferenceCount() == 1);
}

TEST_CASE("SharedPointer.WeakPinExpired")
{
	TWeakPtr<int, ESPMode::ThreadSafe> Weak;
	{
		TSharedPtr<int, ESPMode::ThreadSafe> Shared(new int(42));
		Weak = Shared;
	}

	AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(!Weak.Pin().IsValid());
		});

	REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			REQUIRE(!Weak.Pin().IsValid());
			AutoRTFM::AbortTransaction();
		}));
}

TEST_CASE("SharedPointer.WeakCopyAndReleaseAbort")
{
	TSharedPtr<int, ESPMode::ThreadSafe> Shared(new int(42));
	TWeakPtr<int, ESPMode::ThreadSafe> Weak(Shared);

	REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			TWeakPtr<int, ESPMode::ThreadSafe> Copy = Weak;
			REQUIRE(Copy.IsValid());
			Copy.Reset();
			AutoRTFM::AbortTransaction();
		}));

	REQUIRE(Weak.IsValid());
	REQUIRE(Shared.GetSharedReferenceCount() == 1);
}

TEST_CASE("SharedPointer.LastReleaseInTransactionDeferredToCommit")
{
	bool bDestroyed = false;
	struct FDestructionTracker
	{
		bool& bDestroyed;
		~FDestructionTracker() { bDestroyed = true; }
	};

	TSharedPtr<FDestructionTracker, ESPMode::ThreadSafe> Shared = MakeShared<FDestructionTracker, ESPMode::ThreadSafe>(bDestroyed);

	REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			Shared.Reset();
			REQUIRE(!bDestroyed);
			AutoRTFM::AbortTransaction();
		}));

	REQUIRE(!bDestroyed);
	REQUIRE(Shared.IsValid());

	AutoRTFM::Testing::Commit([&]
		{
			Shared.Reset();
			REQUIRE(!bDestroyed);
		});

	REQUIRE(bDestroyed);
	REQUIRE(!Shared.IsValid());
}

namespace
{
	struct FSharedPtrNotThreadSafeTracker
	{
		int& DestroyCount;
		~FSharedPtrNotThreadSafeTracker() { ++DestroyCount; }
	};
}

TEST_CASE("SharedPointer.NotThreadSafeDestroyInTransaction")
{
	int DestroyCount = 0;

	AutoRTFM::Testing::Commit([&]
		{
			TSharedPtr<FSharedPtrNotThreadSafeTracker, ESPMode::NotThreadSafe> Ptr = MakeShared<FSharedPtrNotThreadSafeTracker, ESPMode::NotThreadSafe>(DestroyCount);
			Ptr.Reset();
			REQUIRE(DestroyCount == 1);
		});

	REQUIRE(DestroyCount == 1);

	REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
		{
			TSharedPtr<FSharedPtrNotThreadSafeTracker, ESPMode::NotThreadSafe> Ptr(new FSharedPtrNotThreadSafeTracker{DestroyCount});
			Ptr.Reset();
			REQUIRE(DestroyCount == 2);
			AutoRTFM::AbortTransaction();
		}));

	REQUIRE(DestroyCount == 1);
}
