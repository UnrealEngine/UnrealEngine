// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Misc/App.h"
#include "AutoRTFM.h"
#include "Framework/Threading.h"
#include "HAL/Event.h"
#include "HAL/Thread.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_AUTORTFM

#define CHECK_EQ(A, B) \
	do { TestEqual(TEXT(__FILE__ ":" UE_STRINGIZE(__LINE__) ": TestEqual(" #A ", " #B ")"), (A), (B)); } while (0)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoRTFMChaosPhysSceneLock, "AutoRTFM + FPhysSceneLock", \
	                             EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | \
								 EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext)

bool FAutoRTFMChaosPhysSceneLock::RunTest(const FString& Parameters)
{
	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		ExecutionInfo.AddEvent(FAutomationEvent(EAutomationEventType::Info, 
								                TEXT("SKIPPED 'FAutoRTFMChaosPhysSceneLock' test. AutoRTFM disabled.")));
		return true;
	}

	auto CheckEqualBool = [this] AUTORTFM_OPEN (bool bActual, bool bExpected)
	{
		CHECK_EQ(bActual, bExpected);
	};

	auto TakeRecursiveReadLock = [] AUTORTFM_ENABLE (Chaos::FPhysSceneLock& Lock)
	{
		Lock.ReadLock();
		Lock.ReadLock();
	};

	auto ReleaseRecursiveReadLock = [] AUTORTFM_ENABLE (Chaos::FPhysSceneLock& Lock)
	{
		Lock.ReadUnlock();
		Lock.ReadUnlock();
	};

	auto TakeRecursiveWriteLock = [] AUTORTFM_ENABLE (Chaos::FPhysSceneLock& Lock)
	{
		Lock.WriteLock();
		Lock.WriteLock();
		Lock.ReadLock();
	};

	auto ReleaseRecursiveWriteLock = [] AUTORTFM_ENABLE (Chaos::FPhysSceneLock& Lock)
	{
		Lock.ReadUnlock();
		Lock.WriteUnlock();
		Lock.WriteUnlock();
	};

	auto TryReadLockAndUnlock = [&CheckEqualBool] AUTORTFM_ENABLE (Chaos::FPhysSceneLock& Lock)
	{
		const bool bLocked = Lock.TryReadLock();
		CheckEqualBool(bLocked, true);
		if (bLocked)
		{
			Lock.ReadUnlock();
		}
	};

	auto TryWriteLockAndUnlock = [&CheckEqualBool] AUTORTFM_ENABLE (Chaos::FPhysSceneLock& Lock)
	{
		const bool bLocked = Lock.TryWriteLock();
		CheckEqualBool(bLocked, true);
		if (bLocked)
		{
			Lock.WriteUnlock();
		}
	};

	auto TryReadLockAndAbort = [&CheckEqualBool] AUTORTFM_ENABLE (Chaos::FPhysSceneLock& Lock)
	{
		const bool bLocked = Lock.TryReadLock();
		CheckEqualBool(bLocked, true);
		AutoRTFM::AbortTransaction();
	};

	auto TryWriteLockAndAbort = [&CheckEqualBool] AUTORTFM_ENABLE (Chaos::FPhysSceneLock& Lock)
	{
		const bool bLocked = Lock.TryWriteLock();
		CheckEqualBool(bLocked, true);
		AutoRTFM::AbortTransaction();
	};

	auto TestContendedTryLocks = [this, &CheckEqualBool](Chaos::FPhysSceneLock& Lock)
	{
		FEventRef WorkerHasWriteLock;
		FEventRef ReleaseWorker;

		FThread Worker(TEXT("AutoRTFMPhysSceneLockContendedTryLocks"), [&Lock, &WorkerHasWriteLock, &ReleaseWorker]
		{
			Lock.WriteLock();
			WorkerHasWriteLock->Trigger();
			ReleaseWorker->Wait();
			Lock.WriteUnlock();
		});

		const bool bWorkerHasWriteLock = WorkerHasWriteLock->Wait(5000);
		CheckEqualBool(bWorkerHasWriteLock, true);

		if (bWorkerHasWriteLock)
		{
			const bool bReadLocked = Lock.TryReadLock();
			CheckEqualBool(bReadLocked, false);

			const bool bWriteLocked = Lock.TryWriteLock();
			CheckEqualBool(bWriteLocked, false);

			AutoRTFM::Transact([&]
				{
					const bool bReadLockedInTransaction = Lock.TryReadLock();
					CheckEqualBool(bReadLockedInTransaction, false);

					const bool bWriteLockedInTransaction = Lock.TryWriteLock();
					CheckEqualBool(bWriteLockedInTransaction, false);
				});
		}

		ReleaseWorker->Trigger();
		Worker.Join();
	};

	// It should be safe to declare when not used.
	AutoRTFM::Transact([&]
		{
			Chaos::FPhysSceneLock CreateInTransaction;
		});

	// Read locks then abort are fine.
	AutoRTFM::Transact([&]
		{
			Chaos::FPhysSceneLock CreateInTransaction;
			TakeRecursiveReadLock(CreateInTransaction);
			AutoRTFM::AbortTransaction();
		});

	// Read lock/unlock pairs then abort are fine.
	AutoRTFM::Transact([&]
		{
			Chaos::FPhysSceneLock CreateInTransaction;

			TakeRecursiveReadLock(CreateInTransaction);
			ReleaseRecursiveReadLock(CreateInTransaction);
			AutoRTFM::AbortTransaction();
		});

	// Read lock/unlock pairs are fine.
	AutoRTFM::Transact([&]
		{
			Chaos::FPhysSceneLock CreateInTransaction;

			TakeRecursiveReadLock(CreateInTransaction);
			ReleaseRecursiveReadLock(CreateInTransaction);
		});

	// Write locks then abort are fine.
	AutoRTFM::Transact([&]
		{
			Chaos::FPhysSceneLock CreateInTransaction;
			TakeRecursiveWriteLock(CreateInTransaction);
			AutoRTFM::AbortTransaction();
		});

	// Write lock/unlock pairs then abort are fine.
	AutoRTFM::Transact([&]
		{
			Chaos::FPhysSceneLock CreateInTransaction;

			TakeRecursiveWriteLock(CreateInTransaction);
			ReleaseRecursiveWriteLock(CreateInTransaction);
			AutoRTFM::AbortTransaction();
		});

	// Write lock/unlock pairs are fine.
	AutoRTFM::Transact([&]
		{
			Chaos::FPhysSceneLock CreateInTransaction;

			TakeRecursiveWriteLock(CreateInTransaction);
			ReleaseRecursiveWriteLock(CreateInTransaction);
		});

	// Try lock operations on a lock created within a transaction.
	AutoRTFM::Transact([&]
		{
			Chaos::FPhysSceneLock CreateInTransaction;
			TryReadLockAndUnlock(CreateInTransaction);
		});

	AutoRTFM::Transact([&]
		{
			Chaos::FPhysSceneLock CreateInTransaction;
			TryReadLockAndAbort(CreateInTransaction);
		});

	AutoRTFM::Transact([&]
		{
			Chaos::FPhysSceneLock CreateInTransaction;
			TryWriteLockAndUnlock(CreateInTransaction);
		});

	AutoRTFM::Transact([&]
		{
			Chaos::FPhysSceneLock CreateInTransaction;
			TryWriteLockAndAbort(CreateInTransaction);
		});

	// Now do the same but outwith a transaction.
	Chaos::FPhysSceneLock CreateOutwithTransaction;

	// Read locks then abort are fine.

	AutoRTFM::Transact([&]
		{
			TakeRecursiveReadLock(CreateOutwithTransaction);
			AutoRTFM::AbortTransaction();
		});

	// Read lock/unlock pairs then abort are fine.
	AutoRTFM::Transact([&]
		{
			TakeRecursiveReadLock(CreateOutwithTransaction);
			ReleaseRecursiveReadLock(CreateOutwithTransaction);
			AutoRTFM::AbortTransaction();
		});

	// Read lock/unlock pairs are fine.
	AutoRTFM::Transact([&]
		{
			TakeRecursiveReadLock(CreateOutwithTransaction);
			ReleaseRecursiveReadLock(CreateOutwithTransaction);
		});

	// Write locks then abort are fine.
	AutoRTFM::Transact([&]
		{
			TakeRecursiveWriteLock(CreateOutwithTransaction);
			AutoRTFM::AbortTransaction();
		});

	// Write lock/unlock pairs then abort are fine.
	AutoRTFM::Transact([&]
		{
			TakeRecursiveWriteLock(CreateOutwithTransaction);
			ReleaseRecursiveWriteLock(CreateOutwithTransaction);
			AutoRTFM::AbortTransaction();
		});

	// Write lock/unlock pairs are fine.
	AutoRTFM::Transact([&]
		{
			TakeRecursiveWriteLock(CreateOutwithTransaction);
			ReleaseRecursiveWriteLock(CreateOutwithTransaction);
		});

	// Try lock operations on a lock created outwith a transaction but used within one.
	AutoRTFM::Transact([&]
		{
			TryReadLockAndUnlock(CreateOutwithTransaction);
		});

	AutoRTFM::Transact([&]
		{
			TryReadLockAndAbort(CreateOutwithTransaction);
		});

	AutoRTFM::Transact([&]
		{
			TryWriteLockAndUnlock(CreateOutwithTransaction);
		});

	AutoRTFM::Transact([&]
		{
			TryWriteLockAndAbort(CreateOutwithTransaction);
		});

	// Try lock operations fully outside transactions.
	Chaos::FPhysSceneLock TryLockOutsideTransaction;
	TryReadLockAndUnlock(TryLockOutsideTransaction);
	TryWriteLockAndUnlock(TryLockOutsideTransaction);
	TestContendedTryLocks(TryLockOutsideTransaction);

	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS && UE_AUTORTFM
