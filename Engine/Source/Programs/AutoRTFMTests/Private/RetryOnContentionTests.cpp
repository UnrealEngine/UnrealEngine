// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Root-cause tests for CL 54736370 (backed out in 54824401): transactionally safe mutexes that abort and retry the
// whole transaction nest when they cannot take a lock. Every test holds the mutex from plain (non-transactional)
// code on another thread, then locks it from one kind of call site inside a transaction:
// - closed code, where the retry is designed to happen;
// - open code inside a transaction, e.g. a UE_AUTORTFM_OPEN block;
// - the VerseVM's pattern: TransactThenOpen, StartTransaction() from the open, natives called through Close();
// - an on-commit handler.
// Each test attaches what it observed with CATCH_INFO, so a failing assertion prints it.

#include "AutoRTFM.h"
#include "AutoRTFMTestUtils.h"
#include "Catch2Includes.h"
#include "Async/TransactionallySafeMutex.h"
#include "Async/TransactionallySafeSharedMutex.h"
#include "Async/TransactionallySafeSharedRecursiveMutex.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Tests/EnsureScope.h"

#include <atomic>
#include <chrono>
#include <sstream>
#include <string>
#include <thread>

namespace
{

// How long the other thread holds the mutex in tests whose lock waits instead of retrying. Far longer than
// the spin before a retry, so a contended lock always has to wait or give up at least once.
constexpr std::chrono::milliseconds HoldTime{50};

// How long a holder that expects to be released waits for the signal before giving up and failing the
// test. Only reached if the retry never comes; a passing test never waits it out, so it can be generous
// against scheduling delay on a loaded machine.
constexpr std::chrono::milliseconds ReleaseWaitLimit{10000};

// The expressions of the ensures that failed on any thread, in order.
std::string GEnsureLog;

// Holds a mutex from plain code on another thread until Release(), or until a deadline if the test never calls it.
//
// The deadline is what keeps this safe to use from a test whose lock waits instead of retrying: such a test has no
// moment at which it can say "the retry has happened", so it never releases, and the hold has to end by itself.
// Releasing on a signal alone would leave the two threads waiting on each other.
//
// bWaitForRelease picks which of the two is the expected ending. With it set the test promises to release, the
// deadline is long, and reaching it means the retry never came, which TimedOut() reports as a failure. Without it
// the test may or may not release and reaching HoldTime is an ordinary outcome.
//
// A test whose lock retries must release with ReleaseAndJoin(), not Release(). A retry reruns the body, and the
// body is what takes the lock, so until this thread actually unlocks every rerun fails and retries again. On a
// loaded build agent this thread can go unscheduled long after the signal, and a body that only signals then
// reran tens of thousands of times, running this binary past its CI timeout. Waiting for the unlock before
// contending again makes the retry happen exactly once, however slow the machine is.
template <typename MutexType>
class FHolder
{
public:
	explicit FHolder(MutexType& Mutex, bool bWaitForRelease = false)
		: Thread([this, &Mutex, bWaitForRelease] AUTORTFM_OPEN
		{
			Mutex.Lock();
			bHolding.store(true, std::memory_order_release);
			// The hold only starts timing once the constructor has seen it begin. Otherwise a test thread
			// that goes unscheduled for longer than HoldTime would find the hold already over, and wait
			// for it to begin forever.
			while (!bStarted.load(std::memory_order_acquire))
			{
				std::this_thread::yield();
			}
			const auto Deadline = std::chrono::steady_clock::now()
				+ (bWaitForRelease ? ReleaseWaitLimit : HoldTime);
			while (!bRelease.load() && std::chrono::steady_clock::now() < Deadline)
			{
				std::this_thread::yield();
			}
			bTimedOut = bWaitForRelease && !bRelease.load();
			bHolding.store(false, std::memory_order_release);
			Mutex.Unlock();
		})
	{
		while (!bHolding.load(std::memory_order_acquire))
		{
			std::this_thread::yield();
		}
		bStarted.store(true, std::memory_order_release);
	}

	~FHolder()
	{
		ReleaseAndJoin();
	}

	AUTORTFM_OPEN void Release() { bRelease = true; }

	// Returns once the other thread has unlocked the mutex. Safe to call more than once.
	AUTORTFM_OPEN void ReleaseAndJoin()
	{
		Release();
		if (Thread.joinable())
		{
			Thread.join();
		}
	}

	AUTORTFM_OPEN bool TimedOut() const { return bTimedOut.load(); }

	// True while the other thread holds the mutex: code that believes it holds the mutex must never see this.
	AUTORTFM_OPEN bool IsHolding() const
	{
		return bHolding.load(std::memory_order_acquire);
	}

private:
	std::atomic<bool> bHolding{false};
	std::atomic<bool> bStarted{false};
	std::atomic<bool> bRelease{false};
	std::atomic<bool> bTimedOut{false};
	std::thread Thread;
};

struct FObservations
{
	// Times the locked region ran while the other thread still held the mutex.
	int NumExclusionViolations = 0;
	// Times the locked region ran.
	int NumLockedRegionRuns = 0;
	// Times the transaction body started.
	int NumBodyRuns = 0;
	int NumEnsures = 0;
	bool bMutexLockedAfterwards = false;
	std::string Extra;

	AUTORTFM_OPEN void EnterLockedRegion(bool bHolderHolds)
	{
		NumLockedRegionRuns++;
		if (bHolderHolds)
		{
			NumExclusionViolations++;
		}
	}

	std::string Describe(const char* What) const
	{
		std::ostringstream Stream;
		Stream << What << ": body runs " << NumBodyRuns << ", locked-region runs " << NumLockedRegionRuns
			<< ", exclusion violations " << NumExclusionViolations << ", ensures " << NumEnsures
			<< ", mutex locked afterwards " << bMutexLockedAfterwards << (Extra.empty() ? "" : ", ") << Extra
			<< (GEnsureLog.empty() ? "" : "; ensures: ") << GEnsureLog;
		return Stream.str();
	}
};

bool RecordEnsure(const FEnsureHandlerArgs& Args)
{
	GEnsureLog += GEnsureLog.empty() ? "" : "; ";
	GEnsureLog += Args.Expression ? Args.Expression : "?";
	return true;
}

template <typename MutexType>
bool IsMutexLocked(MutexType& Mutex)
{
	if constexpr (UE::Private::CAllowsIsLocked<MutexType>)
	{
		return Mutex.IsLocked();
	}
	else
	{
		return false;
	}
}

const char* StatusName(AutoRTFM::ETransactionStatus Status)
{
	switch (Status)
	{
		case AutoRTFM::ETransactionStatus::Executing: return "Executing";
		case AutoRTFM::ETransactionStatus::AbortedByRequest: return "AbortedByRequest";
		case AutoRTFM::ETransactionStatus::AbortedByLanguage: return "AbortedByLanguage";
		case AutoRTFM::ETransactionStatus::AbortedByCascadingAbort: return "AbortedByCascadingAbort";
		case AutoRTFM::ETransactionStatus::AbortedByCascadingRetry: return "AbortedByCascadingRetry";
		default: return "Other";
	}
}

} // namespace

#define RETRY_ON_CONTENTION_MUTEX_TYPES \
	UE::FTransactionallySafeMutex, \
	UE::FTransactionallySafeRecursiveMutex, \
	UE::FTransactionallySafeSharedMutex, \
	UE::FTransactionallySafeSharedRecursiveMutex

// The case the change was designed for: the retry keeps the lock correct and the transaction commits.
TEMPLATE_TEST_CASE("RetryOnContention.ClosedLock", "", RETRY_ON_CONTENTION_MUTEX_TYPES)
{
	using MutexType = TestType;
	AUTORTFM_SCOPED_DISABLE_RETRY();
	// Suppress the mutex's retry log; this test retries on purpose.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogCore, ELogVerbosity::Warning);

	MutexType Mutex;
	FObservations Obs;
	bool bHolderTimedOut = false;
	AutoRTFM::ETransactionResult Result;
	{
		FEnsureScope Ensures(RecordEnsure);
		FHolder<MutexType> Holder(Mutex, true);
		Result = AutoRTFM::Transact([&]
		{
			AutoRTFM::Open([&]
			{
				// The second run is the first that can only have come from a retry. The lock has done
				// the thing this test is about by then, so the hold has no reason to continue.
				++Obs.NumBodyRuns;
				if (Obs.NumBodyRuns >= 2)
				{
					Holder.ReleaseAndJoin();
				}
			});

			Mutex.Lock();
			Obs.EnterLockedRegion(Holder.IsHolding());
			Mutex.Unlock();
		});
		Obs.NumEnsures = Ensures.GetCount();
		bHolderTimedOut = Holder.TimedOut();
	}
	Obs.bMutexLockedAfterwards = IsMutexLocked(Mutex);
	CATCH_INFO(Obs.Describe("closed lock"));

	REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
	REQUIRE(!bHolderTimedOut);
	REQUIRE(Obs.NumExclusionViolations == 0);
	REQUIRE(Obs.NumEnsures == 0);
	REQUIRE(!Obs.bMutexLockedAfterwards);
	// The first run always contends and the second never does, so exactly one retry.
	REQUIRE(Obs.NumBodyRuns == 2);
	REQUIRE(Obs.NumLockedRegionRuns == 1);
}

// Open code inside a transaction, such as a UE_AUTORTFM_OPEN block, locks the mutex.
TEMPLATE_TEST_CASE("RetryOnContention.OpenLockInTransaction", "", RETRY_ON_CONTENTION_MUTEX_TYPES)
{
	using MutexType = TestType;
	AUTORTFM_SCOPED_DISABLE_RETRY();

	MutexType Mutex;
	FObservations Obs;
	AutoRTFM::ETransactionResult Result;
	{
		FEnsureScope Ensures(RecordEnsure);
		FHolder<MutexType> Holder(Mutex);
		Result = AutoRTFM::Transact([&]
		{
			AutoRTFM::Open([&]
			{
				Obs.NumBodyRuns++;
				Mutex.Lock();
				Obs.EnterLockedRegion(Holder.IsHolding());
				Mutex.Unlock();
			});
		});
		Obs.NumEnsures = Ensures.GetCount();
	}
	Obs.bMutexLockedAfterwards = IsMutexLocked(Mutex);
	CATCH_INFO(Obs.Describe("open lock in transaction"));

	REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
	REQUIRE(Obs.NumExclusionViolations == 0);
	REQUIRE(Obs.NumEnsures == 0);
	REQUIRE(!Obs.bMutexLockedAfterwards);
}

// The VerseVM's pattern (VVMEnterVMInline.h, VVMTransaction.h): TransactThenOpen, then the interpreter runs in the
// open, starts a child transaction with StartTransaction(), and calls a native through Close(). The native locks the
// mutex. A cascading retry unwinds the interpreter without committing the child transaction, then
// TransactThenOpen reruns the entire entry. The intermediate failed native is expected.
TEMPLATE_TEST_CASE("RetryOnContention.VMNativeLock", "", RETRY_ON_CONTENTION_MUTEX_TYPES)
{
	using MutexType = TestType;
	AUTORTFM_SCOPED_DISABLE_RETRY();
	// Suppress the mutex's retry log; this test retries on purpose.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogCore, ELogVerbosity::Warning);

	MutexType Mutex;
	FObservations Obs;
	int NumNotTransactionalAfterNative = 0;
	int NumFailedNatives = 0;
	int NumRetries = 0;
	int NumAborts = 0;
	int NumCommits = 0;
	int TransactionalValue = 0;
	int NumRollbackFailures = 0;
	bool bHolderTimedOut = false;
	AutoRTFM::ETransactionResult Result;
	std::string FirstFailedNativeStatus;
	{
		FEnsureScope Ensures(RecordEnsure);
		FHolder<MutexType> Holder(Mutex, true);
		Result = AutoRTFM::TransactThenOpen([&]
		{
			Obs.NumBodyRuns++;
			// Released here rather than relying on the on-retry handler below, which a cascading retry
			// can discard, and waited for so the rerun cannot contend again.
			if (Obs.NumBodyRuns >= 2)
			{
				Holder.ReleaseAndJoin();
			}
			AutoRTFM::StartTransaction();
			const AutoRTFM::ETransactionStatus Status = AutoRTFM::Close([&]
			{
				AutoRTFM::Open([&] { NumRollbackFailures += TransactionalValue != 0; });
				++TransactionalValue;
				AutoRTFM::OnAbort([&] { ++NumAborts; });
				AutoRTFM::OnCommit([&] { ++NumCommits; });
				AutoRTFM::OnRetry([&] { ++NumRetries; Holder.Release(); });
				Mutex.Lock();
				Obs.EnterLockedRegion(Holder.IsHolding());
				Mutex.Unlock();
			});
			if (Status != AutoRTFM::ETransactionStatus::Executing && FirstFailedNativeStatus.empty())
			{
				FirstFailedNativeStatus = StatusName(Status);
			}
			if (!AutoRTFM::IsTransactional())
			{
				NumNotTransactionalAfterNative++;
			}
			if (Status == AutoRTFM::ETransactionStatus::Executing)
			{
				AutoRTFM::CommitTransaction();
			}
			else
			{
				// AutoRTFM has already rolled back and popped the transactions, as the VM assumes.
				NumFailedNatives++;
			}
		});
		Obs.NumEnsures = Ensures.GetCount();
		bHolderTimedOut = Holder.TimedOut();
	}
	Obs.bMutexLockedAfterwards = IsMutexLocked(Mutex);
	Obs.Extra = "failed natives " + std::to_string(NumFailedNatives) + ", not transactional after native " +
		std::to_string(NumNotTransactionalAfterNative) + ", first failed native status " + FirstFailedNativeStatus;
	CATCH_INFO(Obs.Describe("VM native lock"));

	REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
	REQUIRE(!bHolderTimedOut);
	REQUIRE(NumFailedNatives == 1);
	REQUIRE(FirstFailedNativeStatus == "AbortedByCascadingRetry");
	REQUIRE(NumRetries == NumFailedNatives);
	REQUIRE(NumAborts == NumRetries);
	REQUIRE(NumNotTransactionalAfterNative == NumFailedNatives);
	REQUIRE(Obs.NumBodyRuns == NumRetries + 1);
	REQUIRE(NumCommits == 1);
	REQUIRE(TransactionalValue == 1);
	REQUIRE(NumRollbackFailures == 0);
	REQUIRE(Obs.NumLockedRegionRuns == 1);
	REQUIRE(Obs.NumExclusionViolations == 0);
	REQUIRE(Obs.NumEnsures == 0);
	REQUIRE(!Obs.bMutexLockedAfterwards);
}

// The VerseVM's pattern again, but the interpreter itself locks the mutex in the open, between StartTransaction()
// and CommitTransaction(), as runtime code called from the interpreter loop does.
TEMPLATE_TEST_CASE("RetryOnContention.VMInterpreterLock", "", RETRY_ON_CONTENTION_MUTEX_TYPES)
{
	using MutexType = TestType;
	AUTORTFM_SCOPED_DISABLE_RETRY();

	MutexType Mutex;
	FObservations Obs;
	int NumNotTransactionalAfterLock = 0;
	{
		FEnsureScope Ensures(RecordEnsure);
		FHolder<MutexType> Holder(Mutex);
		AutoRTFM::TransactThenOpen([&]
		{
			Obs.NumBodyRuns++;
			AutoRTFM::StartTransaction();
			Mutex.Lock();
			Obs.EnterLockedRegion(Holder.IsHolding());
			Mutex.Unlock();
			if (!AutoRTFM::IsTransactional())
			{
				NumNotTransactionalAfterLock++;
			}
			else
			{
				AutoRTFM::CommitTransaction();
			}
		});
		Obs.NumEnsures = Ensures.GetCount();
	}
	Obs.bMutexLockedAfterwards = IsMutexLocked(Mutex);
	Obs.Extra = "not transactional after lock " + std::to_string(NumNotTransactionalAfterLock);
	CATCH_INFO(Obs.Describe("VM interpreter lock"));

	REQUIRE(NumNotTransactionalAfterLock == 0);
	REQUIRE(Obs.NumExclusionViolations == 0);
	REQUIRE(Obs.NumEnsures == 0);
	REQUIRE(!Obs.bMutexLockedAfterwards);
}

// An on-commit handler locks the mutex: not idle, so it takes the transactional path too.
TEMPLATE_TEST_CASE("RetryOnContention.LockInOnCommit", "", RETRY_ON_CONTENTION_MUTEX_TYPES)
{
	using MutexType = TestType;
	AUTORTFM_SCOPED_DISABLE_RETRY();

	MutexType Mutex;
	FObservations Obs;
	AutoRTFM::ETransactionResult Result;
	{
		FEnsureScope Ensures(RecordEnsure);
		FHolder<MutexType> Holder(Mutex);
		Result = AutoRTFM::Transact([&]
		{
			AutoRTFM::Open([&] { Obs.NumBodyRuns++; });
			AutoRTFM::OnCommit([&]
			{
				Mutex.Lock();
				Obs.EnterLockedRegion(Holder.IsHolding());
				Mutex.Unlock();
			});
		});
		Obs.NumEnsures = Ensures.GetCount();
	}
	Obs.bMutexLockedAfterwards = IsMutexLocked(Mutex);
	CATCH_INFO(Obs.Describe("lock in on-commit"));

	REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
	REQUIRE(Obs.NumLockedRegionRuns == 1);
	REQUIRE(Obs.NumExclusionViolations == 0);
	REQUIRE(Obs.NumEnsures == 0);
	REQUIRE(!Obs.bMutexLockedAfterwards);
}
