// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Async/SharedLock.h"
#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "AutoRTFMTestUtils.h"
#include "Catch2Includes.h"
#include "ThreadSync.h"
#include "Async/TransactionallySafeMutex.h"
#include "Async/TransactionallySafeSharedMutex.h"
#include "Async/TransactionallySafeSharedRecursiveMutex.h"
#include "Async/TransactionallySafeMutexPool.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/ScopedCVar.h"
#include "Tests/EnsureScope.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <vector>

TEMPLATE_TEST_CASE("MutexTests", "", 
	UE::FTransactionallySafeMutex,
	UE::FTransactionallySafeRecursiveMutex,
	UE::FTransactionallySafeSharedMutex,
	UE::FTransactionallySafeSharedRecursiveMutex)
{
	using MutexType = TestType;
	
	// TODO(SOL-7661): Unify the transactionally-safe mutex implementations so
	// we can have a consistent set of behaviors across all variants.

	// Some mutex implementations do not currently support having an unbalanced
	// number of calls to Lock() / Unlock().
	constexpr bool bSupportsUnbalancedLockingInTransaction = std::is_same_v<MutexType, UE::FTransactionallySafeMutex>;

	// Some mutex implementations do not currently support locking and unlocking
	// across open / closed boundaries.
	constexpr bool bSupportsMixedOpenCloseLocking = std::is_same_v<MutexType, UE::FTransactionallySafeMutex>;

	// True if the mutex supports TryLock() within a transaction
	constexpr bool bSupportsTryLockInTransaction = true;

	// Some mutex implementations do not currently support Lock() from an open region of a transaction
	// that already holds the lock.
	constexpr bool bSupportsLockFromOpenRegionWhileHeld = !std::is_same_v<MutexType, UE::FTransactionallySafeMutex>;

	// Some mutex implementations do not currently support the IsLocked() method
	constexpr bool bSupportsIsLocked = UE::Private::CAllowsIsLocked<MutexType>;

	// True if the mutex supports recursive locking
	constexpr bool bIsRecursive =
		std::is_same_v<MutexType, UE::FTransactionallySafeRecursiveMutex> ||
		std::is_same_v<MutexType, UE::FTransactionallySafeSharedRecursiveMutex>;

	// True if the mutex is shared
	constexpr bool bIsShared =
		std::is_same_v<MutexType, UE::FTransactionallySafeSharedMutex> ||
		std::is_same_v<MutexType, UE::FTransactionallySafeSharedRecursiveMutex>;

	auto RequireLocked = [](MutexType& Mutex)
	{
		if constexpr (bSupportsIsLocked)
		{
			REQUIRE(Mutex.IsLocked());
		}
		else
		{
			// No way to probe the mutex locked state.
			// As a best effort attempt to unlock and re-lock.
			Mutex.Unlock();
			Mutex.Lock();
		}
	};

	auto RequireNotLocked = [](MutexType& Mutex)
	{
		if constexpr (bSupportsIsLocked)
		{
			REQUIRE(!Mutex.IsLocked());
		}
		else
		{
			// No way to probe the mutex locked state.
			// As a best effort attempt to lock and unlock.
			Mutex.Lock();
			Mutex.Unlock();
		}
	};

	auto RequireLockSharedState = [](MutexType& Mutex, bool bState)
	{
		if constexpr (bIsShared)
		{
			REQUIRE(Mutex.IsLockShared() == bState);
		}
		else
		{
			FAIL("unsupported lock type");
		}
	};
	auto RequireLockShared = [&RequireLockSharedState](MutexType& Mutex)
	{
		RequireLockSharedState(Mutex, true);
	};
	auto RequireNotSharedLocked = [&RequireLockSharedState](MutexType& Mutex)
	{
		RequireLockSharedState(Mutex, false);
	};

	auto TryLockShared = [](MutexType& Mutex, auto& Link) -> bool
	{
		if constexpr (bIsShared && bIsRecursive)
		{
			return Mutex.TryLockShared(Link);
		}
		else if constexpr (bIsShared && !bIsRecursive)
		{
			return Mutex.TryLockShared();
		}
		else
		{
			FAIL("unsupported lock type");
			return false;
		}
	};

	auto UnlockShared = [](MutexType& Mutex, auto& Link)
	{
		if constexpr (bIsShared && bIsRecursive)
		{
			Mutex.UnlockShared(Link);
		}
		else if constexpr (bIsShared && !bIsRecursive)
		{
			Mutex.UnlockShared();
		}
		else
		{
			FAIL("unsupported lock type");
		}
	};
	
#if UE_BUILD_SHIPPING
	auto GetNumTransactionallySafeMutexPoolsUsed = []() -> int
	{
		// Not supported in shipping, so just return 0 to avoid littering the test code with #if's.
		return 0;
	};
#else
	auto GetNumTransactionallySafeMutexPoolsUsed = []() -> int
	{
		return UE::Private::TransactionallySafeMutexPool::GetNumUsed();
	};
#endif
	
	int NumLocksUsed = GetNumTransactionallySafeMutexPoolsUsed();

	SECTION("Construct Outside Transaction")
	{
		MutexType Mutex;

		AutoRTFM::Testing::Abort([&]
		{
			UE::TScopeLock Lock(Mutex);
			AutoRTFM::AbortTransaction();
		});

		AutoRTFM::Testing::Commit([&]
		{
			UE::TScopeLock Lock(Mutex);
		});
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	SECTION("Construct Inside Transaction")
	{
		AutoRTFM::Testing::Abort([&]
		{
			MutexType Mutex;
			UE::TScopeLock Lock(Mutex);
			AutoRTFM::AbortTransaction();
		});

		AutoRTFM::Testing::Commit([&]
		{
			MutexType Mutex;
			UE::TScopeLock Lock(Mutex);
		});
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	SECTION("IsLocked Outside Transaction")
	{
		MutexType Mutex;

		RequireNotLocked(Mutex);
		Mutex.Lock();
		RequireLocked(Mutex);
		Mutex.Unlock();
		RequireNotLocked(Mutex);
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	SECTION("IsLocked Inside Transaction")
	{
		MutexType Mutex;
		RequireNotLocked(Mutex);

		AutoRTFM::Testing::Commit([&]
		{
			RequireNotLocked(Mutex);
			Mutex.Lock();
			RequireLocked(Mutex);
			Mutex.Unlock();
			RequireLocked(Mutex);
		});

		RequireNotLocked(Mutex);
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	SECTION("Inside Transaction Used In Nested Transaction")
	{
		AutoRTFM::Testing::Abort([&]
		{
			MutexType Mutex;

			AutoRTFM::Testing::Abort([&]
			{
				UE::TScopeLock Lock(Mutex);
				AutoRTFM::CascadingAbortTransaction();
			});
		});

		AutoRTFM::Testing::Commit([&]
		{
			MutexType Mutex;

			AutoRTFM::Testing::Abort([&]
			{
				UE::TScopeLock Lock(Mutex);
				AutoRTFM::AbortTransaction();
			});
		});

		AutoRTFM::Testing::Abort([&]
		{
			MutexType Mutex;

			AutoRTFM::Testing::Commit([&]
			{
				UE::TScopeLock Lock(Mutex);
			});

			AutoRTFM::AbortTransaction();
		});

		AutoRTFM::Testing::Commit([&]
		{
			MutexType Mutex;

			AutoRTFM::Testing::Commit([&]
			{
				UE::TScopeLock Lock(Mutex);
			});
		});
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	SECTION("In Static Local Initializer")
	{
		struct AUTORTFM_ENABLE MyStruct final
		{
			MutexType Mutex;
		};

		auto Lambda = [&] AUTORTFM_ENABLE
		{
			static MyStruct Mine;

			// The above line above allocates a new lock, so update our count.
			NumLocksUsed = GetNumTransactionallySafeMutexPoolsUsed();

			UE::TScopeLock _(Mine.Mutex);
			return 42;
		};

		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(42 == Lambda());
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(42 == Lambda());

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(42 == Lambda());
		});

		REQUIRE(42 == Lambda());
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	SECTION("In Static Local Initializer Called From Open")
	{
		struct AUTORTFM_ENABLE MyStruct final
		{
			MutexType Mutex;
		};

		auto Lambda = [&] AUTORTFM_ENABLE
		{
			static MyStruct Mine;

			// The above line above allocates a new lock, so update our count.
			NumLocksUsed = GetNumTransactionallySafeMutexPoolsUsed();

			UE::TScopeLock _(Mine.Mutex);
			return 42;
		};

		AutoRTFM::Testing::Abort([&]
		{
			AutoRTFM::Open([&] { REQUIRE(42 == Lambda()); });
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(42 == Lambda());

		AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::Open([&] { REQUIRE(42 == Lambda()); });
		});

		REQUIRE(42 == Lambda());
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	SECTION("Delete Heap Allocated Mutex")
	{
		SECTION("SingleThread") // Mutex owned and destructed by this thread
		{
			UE::FTransactionallySafeMutex* const Mutex = new UE::FTransactionallySafeMutex();

			AutoRTFM::Testing::Abort([&]
			{
				Mutex->Lock();
				delete Mutex;
				AutoRTFM::AbortTransaction();
			});

			REQUIRE(!Mutex->IsLocked());

			AutoRTFM::Testing::Commit([&]
			{
				Mutex->Lock();
				delete Mutex;
			});
		}
			
		SECTION("MultiThread") // Mutex owned and destructed by another thread
		{
			// This test does not support retries due to coordination with another thread.
			AutoRTFMTestUtils::FScopedRetry NoRetry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

			enum EState
			{
				InitializeThread,
				MutexReady,
				MutexUsed,
				MutexDeleted,
			};

			UE::FTransactionallySafeMutex* Mutex = nullptr;
			AutoRTFMTestUtils::TThreadEvent<EState> Event{InitializeThread};

			std::thread Thread([&Mutex, &Event] AUTORTFM_OPEN
			{
				Mutex = new UE::FTransactionallySafeMutex();
				Event.Signal(MutexReady);
				Event.Wait(MutexUsed);
				delete Mutex;
				Event.Signal(MutexDeleted);
			});

			Event.Wait(MutexReady);

			SECTION("Lock, Abort, Destroy")
			{
				AutoRTFM::Testing::Abort([&]
				{
					Mutex->Lock();
					AutoRTFM::AbortTransaction();
				});

				REQUIRE(!Mutex->IsLocked());

				Event.Signal(MutexUsed);
				Event.Wait(MutexDeleted);
			}

			SECTION("Lock, Unlock, Destroy, Abort")
			{
				AutoRTFM::Testing::Abort([&]
				{
					Mutex->Lock();
					Mutex->Unlock();

					Event.Signal(MutexUsed);
					Event.Wait(MutexDeleted);

					AutoRTFM::AbortTransaction();
				});
			}

			SECTION("Lock, Unlock, Destroy, Commit")
			{
				AutoRTFM::Testing::Commit([&]
				{
					Mutex->Lock();
					Mutex->Unlock();

					Event.Signal(MutexUsed);
					Event.Wait(MutexDeleted);
				});
			}

			Thread.join();

			// Check after joining; the waits run on workers and in closed code.
			REQUIRE(!Event.HasTimedOut());
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsUnbalancedLockingInTransaction)
	{
		SECTION("Lock Within, Unlock Outside")
		{
			MutexType Mutex;

			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Lock();
			});

			RequireLocked(Mutex);
			Mutex.Unlock();
			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsUnbalancedLockingInTransaction && bSupportsTryLockInTransaction)
	{
		SECTION("TryLock Within, Unlock Outside")
		{
			MutexType Mutex;

			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(Mutex.TryLock());
			});

			RequireLocked(Mutex);
			Mutex.Unlock();
			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsUnbalancedLockingInTransaction)
	{
		SECTION("Lock Outside, Unlock Within")
		{
			MutexType Mutex;
			Mutex.Lock();

			AutoRTFM::Testing::Commit([&]
			{
				RequireLocked(Mutex);
				Mutex.Unlock();
			});

			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsUnbalancedLockingInTransaction)
	{
		SECTION("Lock, Unlock, Lock")
		{
			MutexType Mutex;

			SECTION("Commit")
			{
				AutoRTFM::Testing::Commit([&]
				{
					Mutex.Lock();
					Mutex.Unlock();
					Mutex.Lock();
				});

				RequireLocked(Mutex);
				Mutex.Unlock();
			}

			SECTION("Abort")
			{
				AutoRTFM::Testing::Abort([&]
				{
					Mutex.Lock();
					Mutex.Unlock();
					Mutex.Lock();
					AutoRTFM::AbortTransaction();
				});

				RequireNotLocked(Mutex);
			}
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsUnbalancedLockingInTransaction && bSupportsTryLockInTransaction)
	{
		SECTION("TryLock, Unlock, TryLock")
		{
			MutexType Mutex;

			SECTION("Commit")
			{
				AutoRTFM::Testing::Commit([&]
				{
					REQUIRE(Mutex.TryLock());
					Mutex.Unlock();
					REQUIRE(Mutex.TryLock());
				});

				RequireLocked(Mutex);
				Mutex.Unlock();
			}
				
			SECTION("Abort")
			{
				AutoRTFM::Testing::Abort([&]
				{
					REQUIRE(Mutex.TryLock());
					Mutex.Unlock();
					REQUIRE(Mutex.TryLock());
					AutoRTFM::AbortTransaction();
				});

				RequireNotLocked(Mutex);
			}
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsUnbalancedLockingInTransaction)
	{
		SECTION("Unlock, Lock, Unlock")
		{
			MutexType Mutex;
			Mutex.Lock();

			SECTION("Commit")
			{
				AutoRTFM::Testing::Commit([&]
				{
					Mutex.Unlock();
					Mutex.Lock();
					Mutex.Unlock();
				});

				RequireNotLocked(Mutex);
			}

			SECTION("Commit")
			{
				AutoRTFM::Testing::Abort([&]
				{
					Mutex.Unlock();
					Mutex.Lock();
					Mutex.Unlock();
					AutoRTFM::AbortTransaction();
				});

				RequireLocked(Mutex);
				Mutex.Unlock();
			}
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsUnbalancedLockingInTransaction && bSupportsTryLockInTransaction)
	{
		SECTION("Unlock, TryLock, Unlock")
		{
			MutexType Mutex;
			Mutex.Lock();

			SECTION("Commit")
			{
				AutoRTFM::Testing::Commit([&]
				{
					Mutex.Unlock();
					REQUIRE(Mutex.TryLock());
					Mutex.Unlock();
				});

				RequireNotLocked(Mutex);
			}

			SECTION("Abort")
			{
				AutoRTFM::Testing::Abort([&]
				{
					Mutex.Unlock();
					REQUIRE(Mutex.TryLock());
					Mutex.Unlock();
					AutoRTFM::AbortTransaction();
				});

				RequireLocked(Mutex);
				Mutex.Unlock();
			}
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsUnbalancedLockingInTransaction)
	{
		SECTION("Lock Outside, Unlock & Lock Within")
		{
			MutexType Mutex;
			Mutex.Lock();

			AutoRTFM::Testing::Commit([&]
			{
				RequireLocked(Mutex);
				Mutex.Unlock();
				Mutex.Lock();
			});

			RequireLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsUnbalancedLockingInTransaction)
	{
		SECTION("Commit(Lock, Commit(Unlock))")
		{
			MutexType Mutex;

			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Lock();

				AutoRTFM::Testing::Commit([&]
				{
					Mutex.Unlock();
				});

				RequireLocked(Mutex);
			});

			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsUnbalancedLockingInTransaction)
	{
		SECTION("Abort(Lock, Commit(Unlock, Lock))")
		{
			MutexType Mutex;

			AutoRTFM::Testing::Abort([&]
			{
				Mutex.Lock();

				AutoRTFM::Testing::Commit([&]
				{
					Mutex.Unlock();
					Mutex.Lock();
				});

				RequireLocked(Mutex);

				AutoRTFM::AbortTransaction();
			});

			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	SECTION("Native TryLock Contends With Closed Owner")
	{
		AUTORTFM_SCOPED_DISABLE_RETRY();
		MutexType Mutex;
		AutoRTFM::Testing::Commit([&]
		{
			Mutex.Lock();
			Mutex.Unlock(); // The underlying lock remains held until nest end.
			AutoRTFM::Open([&]
			{
				bool bAcquired = true;
				bool bAcquiredShared = false;
				std::thread Contender([&] AUTORTFM_OPEN
				{
					bAcquired = Mutex.TryLock();
					if (bAcquired) { Mutex.Unlock(); }
					if constexpr (bIsShared)
					{
						UE::Core::Private::FSharedRecursiveMutexLink Link;
						bAcquiredShared = TryLockShared(Mutex, Link);
						if (bAcquiredShared) { UnlockShared(Mutex, Link); }
					}
				});
				Contender.join();
				REQUIRE(!bAcquired);
				REQUIRE(!bAcquiredShared);
			});
		});
		REQUIRE(Mutex.TryLock());
		Mutex.Unlock();
	}

	if constexpr (bSupportsUnbalancedLockingInTransaction)
	{
		// The child's abort rolls back its handler registration, so the parent must register again.
		SECTION("Lock Outside, Commit(Abort(Unlock), Unlock)")
		{
			MutexType Mutex;
			Mutex.Lock();

			AutoRTFM::Testing::Commit([&]
			{
				AutoRTFM::Testing::Abort([&]
				{
					Mutex.Unlock();
					AutoRTFM::AbortTransaction();
				});

				RequireLocked(Mutex);
				Mutex.Unlock();
			});

			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsUnbalancedLockingInTransaction)
	{
		// The child's handlers move to the parent, which clears ownership when it aborts.
		SECTION("Lock Outside, Abort(Commit(Unlock))")
		{
			MutexType Mutex;
			Mutex.Lock();

			AutoRTFM::Testing::Abort([&]
			{
				AutoRTFM::Testing::Commit([&]
				{
					Mutex.Unlock();
				});

				RequireLocked(Mutex);
				AutoRTFM::AbortTransaction();
			});

			RequireLocked(Mutex);
			Mutex.Unlock();
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsUnbalancedLockingInTransaction)
	{
		SECTION("Lock Outside, Commit(Commit(Unlock), Lock)")
		{
			MutexType Mutex;
			Mutex.Lock();

			AutoRTFM::Testing::Commit([&]
			{
				AutoRTFM::Testing::Commit([&]
				{
					Mutex.Unlock();
				});

				Mutex.Lock();
			});

			RequireLocked(Mutex);
			Mutex.Unlock();
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsUnbalancedLockingInTransaction)
	{
		SECTION("Contended Lock")
		{
			// These subtests do not support transactional retries.
			AUTORTFM_SCOPED_DISABLE_RETRY();

			SECTION("Transaction Parks Contender")
			{
				MutexType Mutex;
				std::atomic_uint Orderer = 0;

				std::thread Contender([&] AUTORTFM_OPEN
				{
					while (0 == Orderer) {} // wait on main thread
					Mutex.Lock();
				});

				AutoRTFM::Testing::Commit([&]
				{
					Mutex.Lock();
					AutoRTFM::Open([&]
					{
						Orderer += 1; // unblock contender
						std::this_thread::sleep_for(std::chrono::milliseconds(100));
					});
					Mutex.Unlock();
				});

				Contender.join();
				Mutex.Unlock();
			}
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	SECTION("In On-Commit")
	{
		if constexpr (bSupportsUnbalancedLockingInTransaction)
		{
			SECTION("Transact(Lock, Unlock-On-Commit)")
			{
				MutexType Mutex;
				AutoRTFM::Testing::Commit([&]
				{
					Mutex.Lock();

					AutoRTFM::OnCommit([&]
					{
						RequireLocked(Mutex);
						Mutex.Unlock();
						RequireNotLocked(Mutex);
					});
				});
			}
		}

		if constexpr (bSupportsUnbalancedLockingInTransaction)
		{
			SECTION("Transact(Unlock-On-Commit, Lock)")
			{
				MutexType Mutex;
				AutoRTFM::Testing::Commit([&]
				{
					AutoRTFM::OnCommit([&]
					{
						RequireLocked(Mutex);
						Mutex.Unlock();
						RequireLocked(Mutex);
					});
						
					Mutex.Lock();
				});
			}
		}

		if constexpr (bSupportsUnbalancedLockingInTransaction && bSupportsTryLockInTransaction)
		{
			SECTION("Transact(TryLock, Unlock-On-Commit)")
			{
				MutexType Mutex;
				AutoRTFM::Testing::Commit([&]
				{
					REQUIRE(Mutex.TryLock());
					REQUIRE(!Mutex.TryLock());

					AutoRTFM::OnCommit([&]
					{
						RequireLocked(Mutex);
						Mutex.Unlock();
						RequireNotLocked(Mutex);
					});
				});
			}
		}

		if constexpr (bSupportsUnbalancedLockingInTransaction && bSupportsTryLockInTransaction)
		{
			SECTION("Transact(Unlock-On-Commit, TryLock)")
			{
				MutexType Mutex;
				AutoRTFM::Testing::Commit([&]
				{
					AutoRTFM::OnCommit([&]
					{
						RequireLocked(Mutex);
						Mutex.Unlock();
						RequireLocked(Mutex);
					});
						
					REQUIRE(Mutex.TryLock());
				});
			}
		}

		if constexpr (bSupportsUnbalancedLockingInTransaction)
		{
			SECTION("Lock, Transact(Lock-On-Commit, Unlock)")
			{
				MutexType Mutex;
				Mutex.Lock();

				AutoRTFM::Testing::Commit([&]
				{
					AutoRTFM::OnCommit([&]
					{
						RequireLocked(Mutex);
						Mutex.Lock();
						RequireLocked(Mutex);
					});
						
					Mutex.Unlock();
				});
			}
		}

		if constexpr (bSupportsUnbalancedLockingInTransaction)
		{
			SECTION("Lock, Transact(Unlock, Lock-On-Commit)")
			{
				MutexType Mutex;
				Mutex.Lock();

				AutoRTFM::Testing::Commit([&]
				{
					Mutex.Unlock();

					AutoRTFM::OnCommit([&]
					{
						RequireNotLocked(Mutex);
						Mutex.Lock();
						RequireLocked(Mutex);
					});
				});
			}
		}

		if constexpr (bSupportsUnbalancedLockingInTransaction && bSupportsTryLockInTransaction)
		{
			SECTION("Lock, Transact(Unlock, TryLock-On-Commit)")
			{
				MutexType Mutex;
				Mutex.Lock();

				AutoRTFM::Testing::Commit([&]
				{
					Mutex.Unlock();

					AutoRTFM::OnCommit([&]
					{
						REQUIRE(Mutex.TryLock());
					});
				});
			}
		}

		if constexpr (bSupportsUnbalancedLockingInTransaction && bSupportsTryLockInTransaction)
		{
			SECTION("Lock, Transact(TryLock-On-Commit, Unlock)")
			{
				MutexType Mutex;
				Mutex.Lock();

				AutoRTFM::Testing::Commit([&]
				{
					AutoRTFM::OnCommit([&]
					{
						REQUIRE(Mutex.TryLock());
					});

					Mutex.Unlock();
				});
			}
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	SECTION("In On-Abort")
	{
		SECTION("Transact(Check-On-Abort, Lock, Check-On-Abort, Abort)")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Abort([&]
			{
				AutoRTFM::OnAbort([&]
				{
					RequireNotLocked(Mutex);
				});

				Mutex.Lock();

				AutoRTFM::OnAbort([&]
				{
					RequireLocked(Mutex);
				});

				AutoRTFM::AbortTransaction();
			});
		}

		if constexpr (bSupportsTryLockInTransaction)
		{
			SECTION("Transact(Check-On-Abort, TryLock, Check-On-Abort, Abort)")
			{
				MutexType Mutex;
				AutoRTFM::Testing::Abort([&]
				{
					AutoRTFM::OnAbort([&]
					{
						RequireNotLocked(Mutex);
					});
						
					REQUIRE(Mutex.TryLock());

					AutoRTFM::OnAbort([&]
					{
						RequireLocked(Mutex);
					});

					AutoRTFM::AbortTransaction();
				});
			}
		}

		if constexpr (bSupportsUnbalancedLockingInTransaction)
		{
			SECTION("Lock, Transact(Check-On-Abort, Unlock, Abort)")
			{
				MutexType Mutex;
				Mutex.Lock();

				AutoRTFM::Testing::Abort([&]
				{
					AutoRTFM::OnAbort([&]
					{
						RequireLocked(Mutex);
					});
						
					Mutex.Unlock();

					AutoRTFM::AbortTransaction();
				});
			}
		}

		if constexpr (bSupportsUnbalancedLockingInTransaction)
		{
			SECTION("Lock, Transact(Unlock, Check-On-Abort, Abort)")
			{
				MutexType Mutex;
				Mutex.Lock();

				AutoRTFM::Testing::Abort([&]
				{
					Mutex.Unlock();

					AutoRTFM::OnAbort([&]
					{
						RequireLocked(Mutex);
					});

					AutoRTFM::AbortTransaction();
				});
			}
		}

		if constexpr (bSupportsUnbalancedLockingInTransaction && bSupportsTryLockInTransaction)
		{
			SECTION("Lock, Transact(Unlock, TryLock-On-Abort, Abort)")
			{
				MutexType Mutex;
				Mutex.Lock();

				AutoRTFM::Testing::Abort([&]
				{
					Mutex.Unlock();

					AutoRTFM::OnAbort([&]
					{
						REQUIRE(!Mutex.TryLock());
					});

					AutoRTFM::AbortTransaction();
				});
			}
		}

		if constexpr (bSupportsUnbalancedLockingInTransaction && bSupportsTryLockInTransaction)
		{
			SECTION("Lock, Transact(TryLock-On-Abort, Unlock, Abort)")
			{
				MutexType Mutex;
				Mutex.Lock();

				AutoRTFM::Testing::Abort([&]
				{
					AutoRTFM::OnAbort([&]
					{
						REQUIRE(!Mutex.TryLock());
					});

					Mutex.Unlock();

					AutoRTFM::AbortTransaction();
				});

				RequireLocked(Mutex);
			}
		}

		if constexpr (bSupportsUnbalancedLockingInTransaction)
		{
			// The abort handler releases the mutex before the mutex's own handler clears ownership.
			SECTION("Lock, Transact(Unlock, Unlock-On-Abort, Abort)")
			{
				// The abort handler's Unlock() is not idempotent, so run the body once.
				AutoRTFMTestUtils::FScopedRetry NoRetry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

				MutexType Mutex;
				Mutex.Lock();

				AutoRTFM::Testing::Abort([&]
				{
					Mutex.Unlock();

					AutoRTFM::OnAbort([&]
					{
						Mutex.Unlock();
					});

					AutoRTFM::AbortTransaction();
				});

				RequireNotLocked(Mutex);
			}
		}

		if constexpr (bSupportsUnbalancedLockingInTransaction)
		{
			SECTION("Lock, Transact(Unlock-On-Abort, Unlock, Abort)")
			{
				// The abort handler's Unlock() is not idempotent, so run the body once.
				AutoRTFMTestUtils::FScopedRetry NoRetry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

				MutexType Mutex;
				Mutex.Lock();

				AutoRTFM::Testing::Abort([&]
				{
					AutoRTFM::OnAbort([&]
					{
						Mutex.Unlock();
					});

					Mutex.Unlock();

					AutoRTFM::AbortTransaction();
				});

				RequireNotLocked(Mutex);
			}
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	SECTION("Locked Mutex In Destructed Object")
	{
		struct AUTORTFM_ENABLE MyStruct final
		{
			MutexType Mutex;

			~MyStruct()
			{
				// This zeroes out the mutex's state pointer, causing it to leak; real code shouldn't do this!
				memset(this, 0, sizeof(MyStruct));
			}
		};

		std::unique_ptr<MyStruct> Mine(new MyStruct);

		AutoRTFM::Testing::Commit([&]
		{
			Mine->Mutex.Lock();
			Mine.reset();
			REQUIRE(!Mine);
		});

		// The lock inside MyStruct is now permanently leaked. We account for this pool size increase here.
		NumLocksUsed = GetNumTransactionallySafeMutexPoolsUsed();
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsMixedOpenCloseLocking)
	{
		SECTION("Closed Lock Then Open Unlock")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Lock();
				RequireLocked(Mutex);

				AutoRTFM::Open([&]
				{
					Mutex.Unlock();
				});
			});
			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsMixedOpenCloseLocking && bSupportsTryLockInTransaction)
	{
		SECTION("Closed TryLock Then Open Unlock")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(Mutex.TryLock());
				RequireLocked(Mutex);

				AutoRTFM::Open([&]
				{
					Mutex.Unlock();
				});
			});
			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsMixedOpenCloseLocking)
	{
		SECTION("Open Lock Then Closed Unlock")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				AutoRTFM::Open([&]
				{
					Mutex.Lock();
				});
				RequireLocked(Mutex);

				Mutex.Unlock();
			});
			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsMixedOpenCloseLocking && bSupportsTryLockInTransaction)
	{
		SECTION("Open TryLock Then Closed Unlock")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				AutoRTFM::Open([&]
				{
					REQUIRE(Mutex.TryLock());
				});
				RequireLocked(Mutex);

				Mutex.Unlock();
			});
			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsRecursive)
	{
		SECTION("Transact(Lock(Lock()))")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				RequireNotLocked(Mutex);
				{
					UE::TScopeLock LockA(Mutex);
					RequireLocked(Mutex);
					{
						UE::TScopeLock LockB(Mutex);
						RequireLocked(Mutex);
					}
					RequireLocked(Mutex);
				}
			});
			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsRecursive)
	{
		SECTION("Transact(Open(Lock(Lock())))")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				AutoRTFM::Open([&]
				{
					UE::TScopeLock LockA(Mutex);
					RequireLocked(Mutex);
					{
						UE::TScopeLock LockB(Mutex);
						RequireLocked(Mutex);
					}
					RequireLocked(Mutex);
				});
			});
			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bSupportsLockFromOpenRegionWhileHeld)
	{
		SECTION("Transact(Lock(Open(Lock())))")
		{
			// FSharedMutex is not recursive, so if the open Lock() could reach the underlying lock, this would hang.
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				UE::TScopeLock ClosedLock(Mutex);
				RequireLocked(Mutex);
				AutoRTFM::Open([&]
				{
					UE::TScopeLock OpenLock(Mutex);
					RequireLocked(Mutex);
				});
				RequireLocked(Mutex);
			});
			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsRecursive)
	{
		SECTION("Lock(Lock())")
		{
			MutexType Mutex;
			RequireNotLocked(Mutex);
			{
				UE::TScopeLock LockA(Mutex);
				RequireLocked(Mutex);
				{
					UE::TScopeLock LockB(Mutex);
					RequireLocked(Mutex);
				}
			}
			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsRecursive)
	{
		SECTION("Transact(Lock(Lock(Abort)))")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Abort([&]
			{
				RequireNotLocked(Mutex);
				{
					UE::TScopeLock LockA(Mutex);
					RequireLocked(Mutex);
					{
						UE::TScopeLock LockB(Mutex);
						RequireLocked(Mutex);
						AutoRTFM::AbortTransaction();
					}
				}
			});
			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsRecursive)
	{
		SECTION("Transact(Lock(Lock(), Abort))")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Abort([&]
			{
				RequireNotLocked(Mutex);
				{
					UE::TScopeLock LockA(Mutex);
					RequireLocked(Mutex);
					{
						UE::TScopeLock LockB(Mutex);
						RequireLocked(Mutex);
					}
					AutoRTFM::AbortTransaction();
				}
			});
			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsRecursive)
	{
		SECTION("Transact(Lock(Transact(Lock(), Abort)))")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				RequireNotLocked(Mutex);
				UE::TScopeLock LockA(Mutex);
				RequireLocked(Mutex);
				AutoRTFM::Testing::Abort([&]
				{
					UE::TScopeLock LockB(Mutex);
					RequireLocked(Mutex);
					AutoRTFM::AbortTransaction();
				});
				RequireLocked(Mutex);
			});
			RequireNotLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsShared)
	{
		SECTION("SharedLock()")
		{
			MutexType Mutex;
			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
			{
				UE::TSharedLock LockA(Mutex);
				RequireNotLocked(Mutex);
				RequireLockShared(Mutex);
			}
			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsShared)
	{
		SECTION("TryLockShared, UnlockShared")
		{
			MutexType Mutex;
			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);

			UE::Core::Private::FSharedRecursiveMutexLink Link;
			REQUIRE(TryLockShared(Mutex, Link));
			RequireNotLocked(Mutex);
			RequireLockShared(Mutex);

			UnlockShared(Mutex, Link);
			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsShared)
	{
		SECTION("Commit(TryLockShared, UnlockShared)")
		{
			MutexType Mutex;

			AutoRTFM::Testing::Commit([&]
			{
				RequireNotLocked(Mutex);
				RequireNotSharedLocked(Mutex);

				UE::Core::Private::FSharedRecursiveMutexLink Link;
				REQUIRE(TryLockShared(Mutex, Link));
				RequireLocked(Mutex);  // a transactional LockShared is pessimized to a Lock

				UnlockShared(Mutex, Link);
				RequireLocked(Mutex);  // a transactional lock is held until the transaction completes
			});

			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsShared)
	{
		SECTION("Abort(TryLockShared)")
		{
			MutexType Mutex;

			AutoRTFM::Testing::Abort([&]
			{
				RequireNotLocked(Mutex);
				RequireNotSharedLocked(Mutex);

				UE::Core::Private::FSharedRecursiveMutexLink Link;
				REQUIRE(TryLockShared(Mutex, Link));
				RequireLocked(Mutex);  // a transactional LockShared is pessimized to a Lock

				AutoRTFM::AbortTransaction();
			});

			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsShared)
	{
		SECTION("Lock, TryLockShared, Unlock")
		{
			MutexType Mutex;
			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);

			{
				UE::TScopeLock Lock(Mutex);
				RequireLocked(Mutex);

				UE::Core::Private::FSharedRecursiveMutexLink Link;
				REQUIRE(!TryLockShared(Mutex, Link));
				RequireLocked(Mutex);
			}

			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsShared)
	{
		SECTION("Commit(Lock, TryLockShared, Unlock)")
		{
			MutexType Mutex;

			AutoRTFM::Testing::Commit([&]
			{
				RequireNotLocked(Mutex);
				RequireNotSharedLocked(Mutex);

				{
					UE::TScopeLock Lock(Mutex);
					RequireLocked(Mutex);

					UE::Core::Private::FSharedRecursiveMutexLink Link;
					REQUIRE(!TryLockShared(Mutex, Link));
					RequireLocked(Mutex);
				}
			});

			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsShared)
	{
		SECTION("Commit(Lock, Unlock, TryLockShared)")
		{
			MutexType Mutex;

			AutoRTFM::Testing::Commit([&]
			{
				RequireNotLocked(Mutex);
				RequireNotSharedLocked(Mutex);

				{
					UE::TScopeLock Lock(Mutex);
					RequireLocked(Mutex);
				}

				// This one is logically odd in that we've locked and unlocked above, but
				// since we hold the lock for the duration of the transaction we will fail
				// all subsequent TryLock/TryLockShared after a successful lock.
				UE::Core::Private::FSharedRecursiveMutexLink Link;
				REQUIRE(!TryLockShared(Mutex, Link));
				RequireLocked(Mutex);
			});

			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsShared)
	{
		SECTION("Abort(Lock, TryLockShared)")
		{
			MutexType Mutex;

			AutoRTFM::Testing::Abort([&]
			{
				RequireNotLocked(Mutex);
				RequireNotSharedLocked(Mutex);

				{
					UE::TScopeLock Lock(Mutex);
					RequireLocked(Mutex);

					UE::Core::Private::FSharedRecursiveMutexLink Link;
					REQUIRE(!TryLockShared(Mutex, Link));
					RequireLocked(Mutex);

					AutoRTFM::AbortTransaction();
				}
			});

			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsShared && bIsRecursive)
	{
		SECTION("SharedLock(SharedLock())")
		{
			MutexType Mutex;
			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
			{
				UE::TSharedLock LockA(Mutex);
				RequireNotLocked(Mutex);
				RequireLockShared(Mutex);
				{
					UE::TSharedLock LockB(Mutex);
					RequireNotLocked(Mutex);
					RequireLockShared(Mutex);
				}
				RequireNotLocked(Mutex);
				RequireLockShared(Mutex);
			}
			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsShared && bIsRecursive)
	{
		SECTION("Transact(SharedLock(SharedLock()))")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				RequireNotSharedLocked(Mutex);
				{
					UE::TSharedLock LockA(Mutex);
					RequireLocked(Mutex);
					RequireNotSharedLocked(Mutex);
					{
						UE::TSharedLock LockB(Mutex);
						RequireLocked(Mutex);
						RequireNotSharedLocked(Mutex);
					}
					RequireLocked(Mutex);
					RequireNotSharedLocked(Mutex);
				}
			});
			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsShared && bIsRecursive)
	{
		SECTION("Transact(SharedLock(SharedLock(Abort)))")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Abort([&]
			{
				RequireNotSharedLocked(Mutex);
				{
					UE::TSharedLock LockA(Mutex);
					RequireLocked(Mutex);
					RequireNotSharedLocked(Mutex);
					{
						UE::TSharedLock LockB(Mutex);
						RequireLocked(Mutex);
						RequireNotSharedLocked(Mutex);
						AutoRTFM::AbortTransaction();
					}
				}
			});
			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsShared && bIsRecursive)
	{
		SECTION("Transact(SharedLock(SharedLock(), Abort))")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Abort([&]
			{
				RequireNotSharedLocked(Mutex);
				{
					UE::TSharedLock LockA(Mutex);
					RequireLocked(Mutex);
					RequireNotSharedLocked(Mutex);
					{
						UE::TSharedLock LockB(Mutex);
						RequireLocked(Mutex);
						RequireNotSharedLocked(Mutex);
					}
					AutoRTFM::AbortTransaction();
				}
			});
			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	SECTION("Retry Releases Locks")
	{
		MutexType Mutex;
		bool bAlreadyRetried = false;

		AutoRTFM::Testing::Commit([&]
		{
			// Mutex must start off unlocked.
			RequireNotLocked(Mutex);
			UE::TScopeLock Lock(Mutex);
			RequireLocked(Mutex);

			if (!bAlreadyRetried)
			{
				AutoRTFM::OnRetry([&]
				{
					// Mutex must be unlocked when we reach OnRetry, as OnRetry happens after all OnAborts.
					RequireNotLocked(Mutex);
					bAlreadyRetried = true;
				});

				// Trigger a retry with the lock held.
				AutoRTFM::CascadingRetryTransaction();
			}
		});
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

	if constexpr (bIsShared && bIsRecursive)
	{
		SECTION("Transact(SharedLock(Transact(SharedLock(), Abort)))")
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				RequireNotSharedLocked(Mutex);
				UE::TSharedLock LockA(Mutex);
				RequireLocked(Mutex);
				RequireNotSharedLocked(Mutex);
				AutoRTFM::Testing::Abort([&]
				{
					UE::TSharedLock LockB(Mutex);
					RequireLocked(Mutex);
					RequireNotSharedLocked(Mutex);
					AutoRTFM::AbortTransaction();
				});
				RequireLocked(Mutex);
				RequireNotSharedLocked(Mutex);
			});
			RequireNotLocked(Mutex);
			RequireNotSharedLocked(Mutex);
		}
	}

	REQUIRE(NumLocksUsed == GetNumTransactionallySafeMutexPoolsUsed());

}

// Covers closed contention retry/release and blocking in open re-entry and commit/abort handlers.
TEMPLATE_TEST_CASE("MutexTests.Contention", "",
	UE::FTransactionallySafeMutex,
	UE::FTransactionallySafeRecursiveMutex,
	UE::FTransactionallySafeSharedMutex,
	UE::FTransactionallySafeSharedRecursiveMutex)
{
	using namespace std::chrono_literals;
	using MutexType = TestType;
	// Suppress retry logs during deliberate contention.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogCore, ELogVerbosity::Warning);

	SECTION("Nested closed contention retries and releases earlier locks")
	{
		MutexType First, Contended;
		std::mutex GateMutex;
		std::condition_variable Gate;
		bool bHeld = false;
		bool bRelease = false;
		std::thread Holder([&]
		{
			Contended.Lock();
			{
				std::lock_guard Guard(GateMutex);
				bHeld = true;
			}
			Gate.notify_all();
			{
				std::unique_lock Guard(GateMutex);
				Gate.wait_for(Guard, 10s, [&] { return bRelease; });
			}
			Contended.Unlock();
		});
		bool bHolderReady = false;
		{
			std::unique_lock Guard(GateMutex);
			bHolderReady = Gate.wait_for(Guard, 10s, [&] { return bHeld; });
		}
		if (!bHolderReady)
		{
			{
				std::lock_guard Guard(GateMutex);
				bRelease = true;
			}
			Gate.notify_all();
			Holder.join();
			FAIL("holder did not acquire the mutex in time");
		}
		int Retries = 0;
		bool bReleasedBeforeRetry = true;
		AutoRTFM::Testing::Commit([&]
		{
			First.Lock();
			AutoRTFM::Testing::Commit([&]
			{
				AutoRTFM::OnRetry([&]
				{
					++Retries;
					// The previously acquired lock must also be released.
					bReleasedBeforeRetry &= !First.IsLocked();
					{
						std::lock_guard Guard(GateMutex);
						bRelease = true;
					}
					Gate.notify_all();
				});
				Contended.Lock();
				Contended.Unlock();
			});
			First.Unlock();
		});
		Holder.join();
		REQUIRE(bReleasedBeforeRetry);
		REQUIRE(Retries >= 1);
	}

	SECTION("Open re-entry and commit/abort handlers wait instead of retrying")
	{
		AUTORTFM_SCOPED_DISABLE_RETRY();
		for (int Path = 0; Path != 3; ++Path)
		{
			MutexType Mutex;
			std::atomic<bool> bHeld = false;
			std::atomic<bool> bRelease = false;
			std::atomic<bool> bAttempting = false;
			std::thread Holder([&]
			{
				Mutex.Lock();
				bHeld.store(true);
				const auto Deadline = std::chrono::steady_clock::now() + 10s;
				while (!bRelease.load() && std::chrono::steady_clock::now() < Deadline)
				{
					std::this_thread::yield();
				}
				Mutex.Unlock();
			});
			const auto ReadyDeadline = std::chrono::steady_clock::now() + 10s;
			while (!bHeld.load() && std::chrono::steady_clock::now() < ReadyDeadline)
			{
				std::this_thread::yield();
			}
			if (!bHeld.load())
			{
				bRelease.store(true);
				Holder.join();
				FAIL("holder did not acquire the mutex in time");
			}
			std::thread Releaser([&]
			{
				const auto Deadline = std::chrono::steady_clock::now() + 5s;
				while (!bAttempting.load() && std::chrono::steady_clock::now() < Deadline)
				{
					std::this_thread::yield();
				}
				std::this_thread::sleep_for(100ms); // Longer than the bounded closed spin.
				bRelease.store(true);
			});
			int Retries = 0;
			auto ExercisePath = [&]
			{
				AutoRTFM::OnRetry([&] { ++Retries; });
				if (Path == 0)
				{
					AutoRTFM::Open([&] { bAttempting.store(true); Mutex.Lock(); Mutex.Unlock(); });
				}
				else if (Path == 1)
				{
					AutoRTFM::OnCommit([&] { bAttempting.store(true); Mutex.Lock(); Mutex.Unlock(); });
				}
				else
				{
					AutoRTFM::OnAbort([&] { bAttempting.store(true); Mutex.Lock(); Mutex.Unlock(); });
					AutoRTFM::AbortTransaction();
				}
			};
			if (Path == 2)
			{
				AutoRTFM::Testing::Abort(ExercisePath);
			}
			else
			{
				AutoRTFM::Testing::Commit(ExercisePath);
			}
			Releaser.join();
			Holder.join();
			REQUIRE(bAttempting.load());
			REQUIRE(Retries == 0);
		}
	}
}

// A caller-authored Close() inside Open() may cascade a retry on contention; unlike
// an ordinary open Lock(), its closed Lock() must not block while an earlier lock is held.
TEMPLATE_TEST_CASE("MutexTests.CloseFromOpenContentionRetries", "",
	UE::FTransactionallySafeMutex,
	UE::FTransactionallySafeRecursiveMutex,
	UE::FTransactionallySafeSharedMutex,
	UE::FTransactionallySafeSharedRecursiveMutex)
{
	using namespace std::chrono_literals;
	using MutexType = TestType;
	// Suppress retry logs during deliberate contention.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogCore, ELogVerbosity::Warning);
	constexpr bool bIsShared = std::is_same_v<MutexType, UE::FTransactionallySafeSharedMutex> ||
		std::is_same_v<MutexType, UE::FTransactionallySafeSharedRecursiveMutex>;
	AUTORTFM_SCOPED_DISABLE_RETRY(); // Disable artificial retries, not CascadingRetryTransaction().
	FScopedCVar<bool> EnsureBreakEnabled(TEXT("core.EnsureBreakEnabled"), false, TEXT("AutoRTFMTests"));
	FEnsureScope EnsureScope;

	for (int Mode = 0; Mode != (bIsShared ? 2 : 1); ++Mode)
	{
		MutexType First, Contended;
		std::mutex GateMutex;
		std::condition_variable Gate;
		bool bHeld = false;
		bool bRelease = false;
		bool bHolderTimedOut = false;
		int HolderEnsureCount = -1;
		std::thread Holder([&]
		{
			FEnsureScope HolderEnsureScope;
			Contended.Lock(); // Exclusive holder, even for the LockShared variant.
			{
				std::lock_guard Guard(GateMutex);
				bHeld = true;
			}
			Gate.notify_all();
			{
				std::unique_lock Guard(GateMutex);
				bHolderTimedOut = !Gate.wait_for(Guard, 10s, [&] { return bRelease; });
			}
			Contended.Unlock();
			HolderEnsureCount = HolderEnsureScope.GetCount();
		});
		bool bHolderReady = false;
		{
			std::unique_lock Guard(GateMutex);
			bHolderReady = Gate.wait_for(Guard, 10s, [&] { return bHeld; });
		}
		if (!bHolderReady)
		{
			{
				std::lock_guard Guard(GateMutex);
				bRelease = true;
			}
			Gate.notify_all();
			Holder.join();
			FAIL("holder did not acquire the mutex in time");
		}

		int Retries = 0;
		int SuccessfulCloses = 0;
		bool bReleasedBeforeRetry = true;
		bool bSawAbortedClose = false;
		bool bSawUnwinding = false;
		bool bSawExecutingClose = false;
		AutoRTFM::Testing::Commit([&]
		{
			First.Lock();
			AutoRTFM::OnRetry([&]
			{
				++Retries;
				bReleasedBeforeRetry &= !First.IsLocked();
				{
					std::lock_guard Guard(GateMutex);
					bRelease = true;
				}
				Gate.notify_all();
			});
			AutoRTFM::Open([&]
			{
				const AutoRTFM::ETransactionStatus Status = AutoRTFM::Close([&]
				{
					if constexpr (bIsShared)
					{
						if (Mode == 1)
						{
							UE::TSharedLock SharedLock(Contended);
						}
						else
						{
							Contended.Lock();
							Contended.Unlock();
						}
					}
					else
					{
						Contended.Lock();
						Contended.Unlock();
					}
					AutoRTFM::Open([&] { ++SuccessfulCloses; });
				});
				if (Status == AutoRTFM::ETransactionStatus::AbortedByCascadingRetry)
				{
					bSawAbortedClose = true;
					bSawUnwinding |= AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::Unwinding;
				}
				else if (Status == AutoRTFM::ETransactionStatus::Executing)
				{
					bSawExecutingClose = true;
				}
				// Returning from this open callback while Unwinding is safe.
			});
			First.Unlock();
		});
		{
			std::lock_guard Guard(GateMutex);
			bRelease = true; // Cleanup even if contention unexpectedly did not retry.
		}
		Gate.notify_all();
		Holder.join();
		REQUIRE(!bHolderTimedOut);
		REQUIRE(bReleasedBeforeRetry);
		REQUIRE(Retries >= 1);
		REQUIRE(bSawAbortedClose);
		REQUIRE(bSawUnwinding);
		REQUIRE(bSawExecutingClose);
		REQUIRE(SuccessfulCloses == 1);
		REQUIRE(!First.IsLocked());
		REQUIRE(!Contended.IsLocked());
		REQUIRE(HolderEnsureCount == 0);
		REQUIRE(EnsureScope.GetCount() == 0);
	}
}

// A contended Lock() from an open region must not return before acquiring the mutex.
// The holder deliberately keeps ownership past the bounded spin; no Catch assertions
// run on the worker, and all observations are checked after joining it.
TEMPLATE_TEST_CASE("MutexTests.OpenContentionMustAcquire", "",
	UE::FTransactionallySafeMutex,
	UE::FTransactionallySafeRecursiveMutex,
	UE::FTransactionallySafeSharedMutex,
	UE::FTransactionallySafeSharedRecursiveMutex)
{
	using namespace std::chrono_literals;
	TestType Mutex;
	std::atomic<bool> bHeld = false;
	std::atomic<bool> bAttempting = false;
	std::atomic<bool> bUnlockStarted = false;
	// Balanced locking must not emit an ensure on either thread, even after a contended open call.
	// Ensure handlers are thread-local, so install a scope on each thread. Keep the
	// break setting in the main thread alive until the holder has joined.
	FScopedCVar<bool> EnsureBreakEnabled(TEXT("core.EnsureBreakEnabled"), false, TEXT("AutoRTFMTests"));
	FEnsureScope EnsureScope;
	int HolderEnsureCount = -1;
	std::thread Holder([&]
	{
		FEnsureScope HolderEnsureScope;
		Mutex.Lock();
		bHeld.store(true);
		const auto Deadline = std::chrono::steady_clock::now() + 10s;
		while (!bAttempting.load() && std::chrono::steady_clock::now() < Deadline)
		{
			std::this_thread::yield();
		}
		std::this_thread::sleep_for(200ms);
		bUnlockStarted.store(true);
		Mutex.Unlock();
		HolderEnsureCount = HolderEnsureScope.GetCount();
	});
	const auto Deadline = std::chrono::steady_clock::now() + 10s;
	while (!bHeld.load() && std::chrono::steady_clock::now() < Deadline)
	{
		std::this_thread::yield();
	}
	if (!bHeld.load())
	{
		bAttempting.store(true);
		Holder.join();
		FAIL("holder did not acquire mutex in time");
	}

	bool bReturnedBeforeUnlock = false;
	int Retries = 0;
	// Observe retries rather than relying on the scoped retry setting: that setting
	// does not disable CascadingRetryTransaction(). The nonrecursive mutex enters its
	// internal Close() from this path; the recursive/shared variants lock directly in the open.
	AutoRTFM::Testing::Commit([&]
	{
		AutoRTFM::OnRetry([&] { ++Retries; });
		AutoRTFM::Open([&]
		{
			bAttempting.store(true);
			Mutex.Lock();
			const bool bThisAttemptReturnedEarly = !bUnlockStarted.load();
			bReturnedBeforeUnlock |= bThisAttemptReturnedEarly;
			// If Lock returns early, do not unlock the holder's mutex.
			// Report the failed acquisition after joining instead.
			if (!bThisAttemptReturnedEarly)
			{
				Mutex.Unlock();
			}
		});
	});
	Holder.join();
	REQUIRE(!bReturnedBeforeUnlock);
	REQUIRE(Retries == 0);
	REQUIRE(EnsureScope.GetCount() == 0);
	REQUIRE(HolderEnsureCount == 0);
}

#if !UE_BUILD_SHIPPING
// Each mutex keeps its state in a pooled fixed-size block. A state object that outgrows
// TransactionallySafeMutexPool::PooledObjectSize still works, but silently falls back to a heap
// allocation for every mutex in the engine, so the fit is worth pinning down.
TEMPLATE_TEST_CASE("MutexTests.StateComesFromThePool", "",
	UE::FTransactionallySafeMutex,
	UE::FTransactionallySafeRecursiveMutex,
	UE::FTransactionallySafeSharedMutex,
	UE::FTransactionallySafeSharedRecursiveMutex)
{
	const int NumUsedBefore = UE::Private::TransactionallySafeMutexPool::GetNumUsed();
	{
		TestType Mutex;
		REQUIRE(UE::Private::TransactionallySafeMutexPool::GetNumUsed() == NumUsedBefore + 1);
	}
	REQUIRE(UE::Private::TransactionallySafeMutexPool::GetNumUsed() == NumUsedBefore);
}
#endif // !UE_BUILD_SHIPPING

#if DO_ENSURE
// TTransactionallySafeMutex does not support an unbalanced number of Lock() / Unlock() calls within
// a transaction nest: the underlying lock is taken on the first Lock() and released when the nest
// ends, so a caller whose locking does not balance is left holding a lock that has gone, or expecting
// one that was never taken. Each subtest below drives one of those mistakes and requires that it is
// reported rather than passing silently.
//
// An Unlock() with nothing to unlock is reported where it happens. A Lock() that is never released
// is reported later - when the mutex is next used outside a transaction, or when its state is
// destroyed - never at the end of the nest, so that a mutex locked and then abandoned inside a
// transaction stays silent (see "Locked Mutex In Destructed Object").
//
// FEnsureScope both counts the ensures and keeps them from reaching FDebug::GetNumEnsureFailures(),
// which the test program's exit code is derived from.
TEMPLATE_TEST_CASE("MutexTests.UnbalancedLockingIsDiagnosed", "",
	UE::FTransactionallySafeRecursiveMutex,
	UE::FTransactionallySafeSharedMutex,
	UE::FTransactionallySafeSharedRecursiveMutex)
{
	using MutexType = TestType;

	// A retry would re-run the body against the state the first attempt left behind.
	AUTORTFM_SCOPED_DISABLE_RETRY();

	FScopedCVar<bool> EnsureBreakEnabled(TEXT("core.EnsureBreakEnabled"), false, TEXT("AutoRTFMTests"));
	FEnsureScope EnsureScope;

	SECTION("Unlock Without Lock")
	{
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Unlock();
			});
		}
		REQUIRE(EnsureScope.GetCount() > 0);
	}

	SECTION("One Unlock Too Many")
	{
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Lock();
				Mutex.Unlock();
				Mutex.Unlock();
			});
		}
		REQUIRE(EnsureScope.GetCount() > 0);
	}

	SECTION("One Unlock Too Many After TryLock")
	{
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(Mutex.TryLock());
				Mutex.Unlock();
				Mutex.Unlock();
			});
		}
		REQUIRE(EnsureScope.GetCount() > 0);
	}

	SECTION("Lock Without Unlock")
	{
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Lock();
			});
		}
		REQUIRE(EnsureScope.GetCount() > 0);
	}

	SECTION("TryLock Without Unlock")
	{
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(Mutex.TryLock());
			});
		}
		REQUIRE(EnsureScope.GetCount() > 0);
	}

	SECTION("Recursive Lock Without Matching Unlock")
	{
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Lock();
				Mutex.Lock();
				Mutex.Unlock();
			});
		}
		REQUIRE(EnsureScope.GetCount() > 0);
	}

	SECTION("Locked Within, Then Used Outside")
	{
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Lock();
			});

			// The commit released the underlying lock, so these two balance against each other.
			Mutex.Lock();
			Mutex.Unlock();
		}
		REQUIRE(EnsureScope.GetCount() > 0);
	}

	// The remaining subtests are balanced, and must stay silent.

	SECTION("Balanced Recursive Locking")
	{
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Lock();
				Mutex.Lock();
				Mutex.Unlock();
				Mutex.Unlock();
			});
		}
		REQUIRE(EnsureScope.GetCount() == 0);
	}

	SECTION("Nested Transaction Aborts While Holding The Lock")
	{
		// The lock count is maintained in the closed precisely so that the inner Lock() is rolled
		// back by the abort. Were it tracked in the open, the outer transaction would reach its
		// commit one lock up and report an imbalance that the caller never wrote.
		{
			MutexType Mutex;
			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Lock();

				AutoRTFM::Testing::Abort([&]
				{
					Mutex.Lock();
					AutoRTFM::AbortTransaction();
				});

				Mutex.Unlock();
			});
		}
		REQUIRE(EnsureScope.GetCount() == 0);
	}

	SECTION("Aborted Transaction Never Unlocks")
	{
		// An abort discards the whole nest, including the Lock() that has no Unlock().
		{
			MutexType Mutex;
			AutoRTFM::Testing::Abort([&]
			{
				Mutex.Lock();
				AutoRTFM::AbortTransaction();
			});
		}
		REQUIRE(EnsureScope.GetCount() == 0);
	}

	SECTION("Open Lock Outlives An Abort")
	{
		// A lock taken in an open region is not released by an abort, so the caller still owes the
		// Unlock() afterwards. That pairing is balanced and must stay silent.
		{
			MutexType Mutex;
			AutoRTFM::Testing::Abort([&]
			{
				AutoRTFM::Open([&]
				{
					Mutex.Lock();
				});
				AutoRTFM::AbortTransaction();
			});

			Mutex.Unlock();
		}
		REQUIRE(EnsureScope.GetCount() == 0);
	}
}
#endif // DO_ENSURE

TEMPLATE_TEST_CASE("MutexTests.Benchmarks", "", 
	UE::FTransactionallySafeMutex,
	UE::FTransactionallySafeRecursiveMutex,
	UE::FTransactionallySafeSharedMutex,
	UE::FTransactionallySafeSharedRecursiveMutex)
{
	using MutexType = TestType;
	constexpr int Iterations = 10000;

	BENCHMARK("Loop(Transact(Ctor, Lock, Unlock, Dtor))")
	{
		for (int Index = 0; Index < Iterations; ++Index)
		{
			AutoRTFM::Testing::Commit([&]
			{
				MutexType Mutex;
				Mutex.Lock();
				Mutex.Unlock();
			});
		}
	};

	BENCHMARK("Transact(Loop(Ctor, Lock, Unlock, Dtor))")
	{
		AutoRTFM::Testing::Commit([&]
		{
			for (int Index = 0; Index < Iterations; ++Index)
			{
				MutexType Mutex;
				Mutex.Lock();
				Mutex.Unlock();
			}
		});
	};

	BENCHMARK("Transact(Loop(Lock, Unlock))")
	{
		MutexType Mutex;
		AutoRTFM::Testing::Commit([&]
		{
			for (int Index = 0; Index < Iterations; ++Index)
			{
				Mutex.Lock();
				Mutex.Unlock();
			}
		});
	};

	BENCHMARK("Transact(Loop(Lock), Loop(Unlock))")
	{
		MutexType Mutex[Iterations];
		AutoRTFM::Testing::Commit([&]
		{
			for (int Index = 0; Index < Iterations; ++Index)
			{
				Mutex[Index].Lock();
			}
			for (int Index = 0; Index < Iterations; ++Index)
			{
				Mutex[Index].Unlock();
			}
		});
	};

	BENCHMARK("Loop(Transact(Ctor, Lock, Unlock, Dtor, Abort))")
	{
		for (int Index = 0; Index < Iterations; ++Index)
		{
			AutoRTFM::Testing::Abort([&]
			{
				MutexType Mutex;
				Mutex.Lock();
				Mutex.Unlock();
				AutoRTFM::AbortTransaction();
			});
		}
	};

	BENCHMARK("Transact(Loop(Ctor, Lock, Unlock, Dtor), Abort)")
	{
		AutoRTFM::Testing::Abort([&]
		{
			for (int Index = 0; Index < Iterations; ++Index)
			{
				MutexType Mutex;
				Mutex.Lock();
				Mutex.Unlock();
			}
			AutoRTFM::AbortTransaction();
		});
	};

	BENCHMARK("Transact(Loop(Lock, Unlock), Abort)")
	{
		MutexType Mutex;
		AutoRTFM::Testing::Abort([&]
		{
			for (int Index = 0; Index < Iterations; ++Index)
			{
				Mutex.Lock();
				Mutex.Unlock();
			}
			AutoRTFM::AbortTransaction();
		});
	};

	BENCHMARK("Transact(Loop(Lock), Loop(Unlock), Abort)")
	{
		MutexType Mutex[Iterations];
		AutoRTFM::Testing::Abort([&]
		{
			for (int Index = 0; Index < Iterations; ++Index)
			{
				Mutex[Index].Lock();
			}
			for (int Index = 0; Index < Iterations; ++Index)
			{
				Mutex[Index].Unlock();
			}
			AutoRTFM::AbortTransaction();
		});
	};
}

// Each nest holds the mutex until it ends, protecting writes through commit or rollback.
TEMPLATE_TEST_CASE("MutexTests.ContentionBetweenTransactionsOnDifferentThreads", "",
	UE::FTransactionallySafeMutex,
	UE::FTransactionallySafeRecursiveMutex,
	UE::FTransactionallySafeSharedMutex,
	UE::FTransactionallySafeSharedRecursiveMutex)
{
	using MutexType = TestType;
	// Suppress retry logs during deliberate contention.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogCore, ELogVerbosity::Warning);

	constexpr int NumThreads = 4;
	constexpr int NumIterations = 500;

	MutexType Mutex;
	// Guarded by Mutex, and written transactionally by every thread.
	int Counter = 0;
	std::atomic<int> NumReady{0};
	std::atomic<int> NumCommitted{0};

	std::vector<std::thread> Threads;
	Threads.reserve(NumThreads);
	for (int ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
	{
		Threads.emplace_back([&] AUTORTFM_OPEN
		{
			// Start together to force contention.
			NumReady.fetch_add(1, std::memory_order_release);
			while (NumReady.load(std::memory_order_acquire) < NumThreads)
			{
				std::this_thread::yield();
			}

			for (int Iteration = 0; Iteration < NumIterations; ++Iteration)
			{
				// Relocking must preserve this nest's ownership, including after another nest aborts.
				const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
				{
					Mutex.Lock();
					Counter += 1;
					Mutex.Unlock();
					Mutex.Lock();
					Mutex.Unlock();
				});
				if (Result == AutoRTFM::ETransactionResult::Committed)
				{
					NumCommitted.fetch_add(1, std::memory_order_relaxed);
				}
			}
		});
	}

	for (std::thread& Thread : Threads)
	{
		Thread.join();
	}

	REQUIRE(NumCommitted.load() == NumThreads * NumIterations);
	REQUIRE(Counter == NumThreads * NumIterations);
	if constexpr (UE::Private::CAllowsIsLocked<MutexType>)
	{
		REQUIRE(!Mutex.IsLocked());
	}
}

// Test contention between aborting nests and nests that commit and relock.
// Closed Lock() retries after losing ownership, so this cannot detect a nest wiping another nest's ownership.
// MutexTests.AbortHandlerUnlockPreservesAnotherNestsOwnership covers that.
TEMPLATE_TEST_CASE("MutexTests.AbortAndReacquireContention", "",
	UE::FTransactionallySafeMutex,
	UE::FTransactionallySafeRecursiveMutex,
	UE::FTransactionallySafeSharedMutex,
	UE::FTransactionallySafeSharedRecursiveMutex)
{
	using MutexType = TestType;
	// Suppress retry logs during deliberate contention.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogCore, ELogVerbosity::Warning);

	constexpr int NumThreads = 8;
	constexpr int NumIterations = 500;

	MutexType Mutex;
	// Guarded by Mutex. Only the committing threads leave a lasting increment.
	int Counter = 0;
	AutoRTFMTestUtils::FThreadCounter NumReady;
	std::atomic<int> NumCommitted{0};
	std::vector<int> StartedTogether(NumThreads, 0);

	std::vector<std::thread> Threads;
	Threads.reserve(NumThreads);
	for (int ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
	{
		// Alternate aborting and committing threads to exercise ownership changes.
		const bool bAborts = (ThreadIndex % 2) == 0;
		Threads.emplace_back([&, ThreadIndex, bAborts] AUTORTFM_OPEN
		{
			NumReady.Arrive();
			if (!NumReady.WaitAtLeast(NumThreads))
			{
				return;
			}
			StartedTogether[ThreadIndex] = 1;

			for (int Iteration = 0; Iteration < NumIterations; ++Iteration)
			{
				const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
				{
					Mutex.Lock();
					Counter += 1;
					if (bAborts)
					{
						// The abort handler clears ownership, then releases the mutex.
						AutoRTFM::AbortTransaction();
					}
					Mutex.Unlock();

					Mutex.Lock();
					Mutex.Unlock();
				});
				if (Result == AutoRTFM::ETransactionResult::Committed)
				{
					NumCommitted.fetch_add(1, std::memory_order_relaxed);
				}
			}
		});
	}

	for (std::thread& Thread : Threads)
	{
		Thread.join();
	}

	for (int ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
	{
		REQUIRE(StartedTogether[ThreadIndex] == 1);
	}
	REQUIRE(NumCommitted.load() == (NumThreads / 2) * NumIterations);
	REQUIRE(Counter == (NumThreads / 2) * NumIterations);
	if constexpr (UE::Private::CAllowsIsLocked<MutexType>)
	{
		REQUIRE(!Mutex.IsLocked());
	}

	// Ownership is clear afterwards, so an ordinary lock still works.
	Mutex.Lock();
	Mutex.Unlock();
}

// An abort handler that unlocks a mutex held from before the transaction lets another nest take it.
// The aborting nest's own abort handler runs later and must not clear the other nest's ownership.
// Without ownership, the other nest's relock fails its spin on a mutex it holds and retries.
TEST_CASE("MutexTests.AbortHandlerUnlockPreservesAnotherNestsOwnership")
{
	// Both transactions must run once so that the other nest's body count shows a retry.
	AutoRTFMTestUtils::FScopedRetry NoRetry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);
	// Suppress retry logs if the other nest does retry.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogCore, ELogVerbosity::Warning);

	enum EState
	{
		Initial,
		OtherNestOwns,
		AbortFinished,
	};

	UE::FTransactionallySafeMutex Mutex;
	AutoRTFMTestUtils::TThreadEvent<EState> Event{Initial};
	std::atomic<int> OtherBodyRuns{0};
	std::thread Other;

	Mutex.Lock();

	AutoRTFM::Testing::Abort([&]
	{
		Mutex.Unlock();

		// Runs before the mutex's own abort handler, which was registered by the Unlock() above.
		AutoRTFM::OnAbort([&]
		{
			Mutex.Unlock();

			Other = std::thread([&] AUTORTFM_OPEN
			{
				AutoRTFM::Transact([&]
				{
					int BodyRun = 0;
					UE_AUTORTFM_OPEN
					{
						BodyRun = OtherBodyRuns.fetch_add(1, std::memory_order_relaxed) + 1;
					};

					Mutex.Lock();

					// Hand over only once: a retried body must not reset the event.
					if (BodyRun == 1)
					{
						UE_AUTORTFM_OPEN
						{
							Event.Signal(OtherNestOwns);
							Event.Wait(AbortFinished);
						};
					}

					Mutex.Unlock();
					Mutex.Lock();
					Mutex.Unlock();
				});
			});

			Event.Wait(OtherNestOwns);
		});

		AutoRTFM::AbortTransaction();
	});

	Event.Signal(AbortFinished);
	Other.join();

	REQUIRE(!Event.HasTimedOut());
	REQUIRE(OtherBodyRuns.load() == 1);
	REQUIRE(!Mutex.IsLocked());
}

// TryLock() fails while another nest owns the mutex and succeeds after it commits.
TEMPLATE_TEST_CASE("MutexTests.TryLockWhileAnotherThreadsTransactionHoldsTheMutex", "",
	UE::FTransactionallySafeMutex,
	UE::FTransactionallySafeRecursiveMutex,
	UE::FTransactionallySafeSharedMutex,
	UE::FTransactionallySafeSharedRecursiveMutex)
{
	using MutexType = TestType;

	// Disable retries so the threads synchronise only once.
	AUTORTFM_SCOPED_DISABLE_RETRY();

	MutexType Mutex;

	// 1: main holds the mutex. 2: contender tried the lock. 3: main committed.
	std::atomic<int> Step{0};
	bool bAcquiredWhileHeld = true;
	bool bAcquiredAfterCommit = false;

	std::thread Contender([&] AUTORTFM_OPEN
	{
		while (Step.load(std::memory_order_acquire) < 1)
		{
			std::this_thread::yield();
		}

		AutoRTFM::Transact([&]
		{
			bAcquiredWhileHeld = Mutex.TryLock();
			if (bAcquiredWhileHeld)
			{
				Mutex.Unlock();
			}
		});
		Step.store(2, std::memory_order_release);

		while (Step.load(std::memory_order_acquire) < 3)
		{
			std::this_thread::yield();
		}

		AutoRTFM::Transact([&]
		{
			bAcquiredAfterCommit = Mutex.TryLock();
			if (bAcquiredAfterCommit)
			{
				Mutex.Unlock();
			}
		});
	});

	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
	{
		Mutex.Lock();
		AutoRTFM::Open([&]
		{
			Step.store(1, std::memory_order_release);
			while (Step.load(std::memory_order_acquire) < 2)
			{
				std::this_thread::yield();
			}
		});
		Mutex.Unlock();
	});
	Step.store(3, std::memory_order_release);
	Contender.join();

	REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
	REQUIRE(!bAcquiredWhileHeld);
	REQUIRE(bAcquiredAfterCommit);
	if constexpr (UE::Private::CAllowsIsLocked<MutexType>)
	{
		REQUIRE(!Mutex.IsLocked());
	}
}

// Lock two mutexes in opposite orders on two threads.
// Contended transactions must retry and release their locks to avoid deadlock.
TEMPLATE_TEST_CASE("MutexTests.OppositeLockOrderBetweenTransactionsOnDifferentThreads", "",
	UE::FTransactionallySafeMutex,
	UE::FTransactionallySafeRecursiveMutex,
	UE::FTransactionallySafeSharedMutex,
	UE::FTransactionallySafeSharedRecursiveMutex)
{
	using MutexType = TestType;
	// Suppress retry logs during deliberate contention.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogCore, ELogVerbosity::Warning);

	constexpr int NumIterations = 200;
	// Deadlocked if no iteration completes for this long. Contended retries make a loaded machine slow,
	// but never this slow between two iterations.
	constexpr std::chrono::seconds DeadlockTimeout{30};
	// Limit the wait to avoid blocking a thread that needs our mutex.
	constexpr std::chrono::milliseconds RendezvousTimeout{2};

	MutexType MutexA;
	MutexType MutexB;
	// Guarded by both mutexes, and written transactionally by both threads.
	int Counter = 0;
	std::atomic<int> NumHoldingFirst[NumIterations] = {};
	std::atomic<int> NumCommitted{0};
	std::atomic<int> NumIterationsDone{0};
	std::atomic<int> NumFinished{0};

	// Called from the threads below, in the open.
	auto Run = [&](MutexType& First, MutexType& Second)
	{
		for (int Iteration = 0; Iteration < NumIterations; ++Iteration)
		{
			const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				First.Lock();
				AutoRTFM::Open([&]
				{
					NumHoldingFirst[Iteration].fetch_add(1, std::memory_order_acq_rel);
					const auto Deadline = std::chrono::steady_clock::now() + RendezvousTimeout;
					while (NumHoldingFirst[Iteration].load(std::memory_order_acquire) < 2 && std::chrono::steady_clock::now() < Deadline)
					{
						std::this_thread::yield();
					}
				});
				Second.Lock();
				Counter += 1;
				Second.Unlock();
				First.Unlock();
			});
			if (Result == AutoRTFM::ETransactionResult::Committed)
			{
				NumCommitted.fetch_add(1, std::memory_order_relaxed);
			}
			NumIterationsDone.fetch_add(1, std::memory_order_relaxed);
		}
		NumFinished.fetch_add(1, std::memory_order_release);
	};

	std::thread ThreadAB([&] AUTORTFM_OPEN { Run(MutexA, MutexB); });
	std::thread ThreadBA([&] AUTORTFM_OPEN { Run(MutexB, MutexA); });

	int LastIterationsDone = -1;
	auto LastProgress = std::chrono::steady_clock::now();
	while (NumFinished.load(std::memory_order_acquire) < 2)
	{
		const int IterationsDone = NumIterationsDone.load(std::memory_order_relaxed);
		const auto Now = std::chrono::steady_clock::now();
		if (IterationsDone != LastIterationsDone)
		{
			LastIterationsDone = IterationsDone;
			LastProgress = Now;
		}
		else if (Now - LastProgress > DeadlockTimeout)
		{
			break;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	// Threads still running reference this frame, so it can be neither joined nor unwound. Exit without
	// running the crash handler, which walks the stuck threads' stacks and can hang on them.
	if (NumFinished.load() != 2)
	{
		CATCH_FAIL_CHECK("Deadlocked: no iteration completed in " << DeadlockTimeout.count() << "s ("
			<< NumIterationsDone.load() << " of " << 2 * NumIterations << " done)");
		std::cout.flush();
		std::fflush(nullptr);
		std::_Exit(EXIT_FAILURE);
	}

	ThreadAB.join();
	ThreadBA.join();

	REQUIRE(NumCommitted.load() == 2 * NumIterations);
	REQUIRE(Counter == 2 * NumIterations);
	if constexpr (UE::Private::CAllowsIsLocked<MutexType>)
	{
		REQUIRE(!MutexA.IsLocked());
		REQUIRE(!MutexB.IsLocked());
	}
}
