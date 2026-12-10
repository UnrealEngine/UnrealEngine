// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// These tests cover starting a transaction from a context that is currently in
// a non-transactional callback (on-commit, on-abort, on-complete or on-retry)
// or within a static local or TLS initializer. In each of these states the context is
// not `OnTrack`, so a new transaction is not treated as a nested child of the
// outer transaction. Instead it runs on a fresh FContext, behaving like an
// independent top-level transaction. This prevents any state from the inner
// transaction leaking into the outer transaction.

#include "AutoRTFM.h"
#include "AutoRTFM/Defines.h"
#include "AutoRTFM/Testing.h"
#include "AutoRTFMTestUtils.h"
#include "Catch2Includes.h"

#include <thread>
#include <vector>

namespace
{

// The callbacks fired by an inner transaction, recorded in the order they run.
enum class EInnerEvent
{
	OnCommit,
	OnAbort,
	OnComplete,
};

// Creates inner transactions while the outer context is in the state described
// by ExpectedStatus, and checks that:
//   * The inner transactions can be created and run to completion.
//   * A committing inner transaction persists its memory writes, and an
//     aborting inner transaction reverts them.
//   * The inner transaction's callbacks run as expected: on-commit and
//     on-complete for a commit, on-abort and on-complete for an abort.
//   * Running an inner transaction does not disturb the outer context's state.
void CheckInnerTransactions(AutoRTFM::EContextStatus ExpectedStatus)
{
	// We really are in the state under test at the point the inner transaction
	// is created.
	REQUIRE(AutoRTFM::ContextStatus() == ExpectedStatus);

	// An inner transaction that commits.
	{
		int Value = 1;
		std::vector<EInnerEvent> Events;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
		{
			Value = 2;
			AutoRTFM::OnCommit([&] { Events.push_back(EInnerEvent::OnCommit); });
			AutoRTFM::OnAbort([&] { Events.push_back(EInnerEvent::OnAbort); });
			AutoRTFM::OnComplete([&] { Events.push_back(EInnerEvent::OnComplete); });
		});

		REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);

		// The write made in the committed transaction persists.
		REQUIRE(Value == 2);

		// The on-commit and on-complete callbacks ran (in that order), but the
		// on-abort callback did not.
		REQUIRE(Events == std::vector<EInnerEvent>{EInnerEvent::OnCommit, EInnerEvent::OnComplete});

		// The outer context is still in the state under test.
		REQUIRE(AutoRTFM::ContextStatus() == ExpectedStatus);
	}

	// An inner transaction that aborts.
	{
		int Value = 1;
		std::vector<EInnerEvent> Events;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
		{
			Value = 2;
			AutoRTFM::OnCommit([&] { Events.push_back(EInnerEvent::OnCommit); });
			AutoRTFM::OnAbort([&] { Events.push_back(EInnerEvent::OnAbort); });
			AutoRTFM::OnComplete([&] { Events.push_back(EInnerEvent::OnComplete); });
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);

		// The write made in the aborted transaction was reverted.
		REQUIRE(Value == 1);

		// The on-abort and on-complete callbacks ran (in that order), but the
		// on-commit callback did not.
		REQUIRE(Events == std::vector<EInnerEvent>{EInnerEvent::OnAbort, EInnerEvent::OnComplete});

		// The outer context is still in the state under test.
		REQUIRE(AutoRTFM::ContextStatus() == ExpectedStatus);
	}
}

}  // namespace

TEST_CASE("InnerTransactions.Committing")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	bool bCallbackRan = false;

	AutoRTFM::Testing::Commit([&]
	{
		AutoRTFM::OnCommit([&]
		{
			bCallbackRan = true;
			CheckInnerTransactions(AutoRTFM::EContextStatus::Committing);
		});
	});

	REQUIRE(bCallbackRan);
}

TEST_CASE("InnerTransactions.Aborting")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	bool bCallbackRan = false;

	AutoRTFM::Testing::Abort([&]
	{
		AutoRTFM::OnAbort([&]
		{
			bCallbackRan = true;
			CheckInnerTransactions(AutoRTFM::EContextStatus::Aborting);
		});
		AutoRTFM::AbortTransaction();
	});

	REQUIRE(bCallbackRan);
}

TEST_CASE("InnerTransactions.Retrying")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	bool bCallbackRan = false;
	bool bHasRetried = false;

	AutoRTFM::Testing::Commit([&]
	{
		if (!bHasRetried)
		{
			AutoRTFM::OnRetry([&]
			{
				bCallbackRan = true;
				CheckInnerTransactions(AutoRTFM::EContextStatus::Retrying);
				bHasRetried = true;
			});
			AutoRTFM::CascadingRetryTransaction();
		}
	});

	REQUIRE(bCallbackRan);
	REQUIRE(bHasRetried);
}

TEST_CASE("InnerTransactions.Completing")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	bool bCallbackRan = false;

	AutoRTFM::Testing::Commit([&]
	{
		AutoRTFM::OnComplete([&]
		{
			bCallbackRan = true;
			CheckInnerTransactions(AutoRTFM::EContextStatus::Completing);
		});
	});

	REQUIRE(bCallbackRan);
}

namespace
{

// Set to true by the static local initializer in the test below, so we can
// confirm the initializer actually ran.
bool bStaticLocalInitializerRan = false;

}  // namespace

TEST_CASE("InnerTransactions.NonTransactionalScope")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	struct AUTORTFM_ENABLE FRunOnFirstConstruction final
	{
		FRunOnFirstConstruction()
		{
			bStaticLocalInitializerRan = true;
			CheckInnerTransactions(AutoRTFM::EContextStatus::NonTransactionalScope);
		}
	};

	AutoRTFM::Testing::Commit([&]
	{
		// The first time this transaction runs, this static local is initialized.
		// Its initializer runs in the open with the context in the
		// NonTransactionalScope state.
		static FRunOnFirstConstruction RunOnce;
	});

	REQUIRE(bStaticLocalInitializerRan);
}

namespace
{

// This constant-initialized result object can record the effects of the
// separate TLS initializer without itself entering a dynamic initializer.
struct FTLSInitializerResults
{
	int InitializerCalls = 0;
	int CommittedInnerValue = 0;
	int AbortedInnerValue = 0;
	int OnCommitCalls = 0;
	int OnAbortCalls = 0;
	int OnCompleteCalls = 0;
};

thread_local FTLSInitializerResults GTLSInitializerResults;

// This runs while the outer transaction is active, but TLS initialization has
// put its context into NonTransactionalScope. Transact must therefore create a
// separate top-level transaction rather than a child of the outer transaction.
AUTORTFM_ENABLE FORCENOINLINE static int InitializeTLSWithInnerTransactions()
{
	FTLSInitializerResults& Results = GTLSInitializerResults;
	++Results.InitializerCalls;
	REQUIRE(AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::NonTransactionalScope);

	Results.CommittedInnerValue = 1;
	REQUIRE(AutoRTFM::ETransactionResult::Committed == AutoRTFM::Transact([&]
	{
		Results.CommittedInnerValue = 2;
		AutoRTFM::OnCommit([&] { ++Results.OnCommitCalls; });
		AutoRTFM::OnAbort([&] { ++Results.OnAbortCalls; });
		AutoRTFM::OnComplete([&] { ++Results.OnCompleteCalls; });
	}));
	REQUIRE(Results.CommittedInnerValue == 2);
	REQUIRE(Results.OnCommitCalls == 1);
	REQUIRE(Results.OnAbortCalls == 0);
	REQUIRE(Results.OnCompleteCalls == 1);
	REQUIRE(AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::NonTransactionalScope);

	Results.AbortedInnerValue = 1;
	REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == AutoRTFM::Transact([&]
	{
		Results.AbortedInnerValue = 2;
		AutoRTFM::OnCommit([&] { ++Results.OnCommitCalls; });
		AutoRTFM::OnAbort([&] { ++Results.OnAbortCalls; });
		AutoRTFM::OnComplete([&] { ++Results.OnCompleteCalls; });
		AutoRTFM::AbortTransaction();
	}));
	REQUIRE(Results.AbortedInnerValue == 1);
	REQUIRE(Results.OnCommitCalls == 1);
	REQUIRE(Results.OnAbortCalls == 1);
	REQUIRE(Results.OnCompleteCalls == 2);
	REQUIRE(AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::NonTransactionalScope);

	return 7;
}

// This dynamically initialized scalar TLS object verifies that its initializer
// can run inner transactions independently while an outer transaction is active.
AUTORTFM_ENABLE FORCENOINLINE static int& GetPODTLS()
{
	static thread_local int Value = InitializeTLSWithInnerTransactions();
	return Value;
}

struct AUTORTFM_ENABLE FNonPODTLS final
{
	FNonPODTLS()
		: Value(InitializeTLSWithInnerTransactions())
	{
	}

	int Value;
};

AUTORTFM_ENABLE FORCENOINLINE static FNonPODTLS& GetNonPODTLS()
{
	static thread_local FNonPODTLS Value;
	return Value;
}

template <typename GetTLS>
void CheckTLSInitializer(bool bCommitOuterTransaction, GetTLS&& GetTLSValue)
{
	// Disable forced retries for deterministic one-time initialization.
	AUTORTFM_SCOPED_DISABLE_RETRY();

	GTLSInitializerResults = {};
	int OuterValue = 1;
	if (bCommitOuterTransaction)
	{
		AutoRTFM::Testing::Commit([&]
		{
			OuterValue = 2;
			REQUIRE(7 == GetTLSValue());
			REQUIRE(AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::OnTrack);
		});
	}
	else
	{
		AutoRTFM::Testing::Abort([&]
		{
			OuterValue = 2;
			REQUIRE(7 == GetTLSValue());
			REQUIRE(AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::OnTrack);
			AutoRTFM::AbortTransaction();
		});
	}

	// The outer write follows normal commit/abort semantics, while the effects
	// of the committed inner transaction survived even an outer abort.
	REQUIRE((bCommitOuterTransaction ? 2 : 1) == OuterValue);
	REQUIRE(2 == GTLSInitializerResults.CommittedInnerValue);
	REQUIRE(1 == GTLSInitializerResults.AbortedInnerValue);
	REQUIRE(1 == GTLSInitializerResults.OnCommitCalls);
	REQUIRE(1 == GTLSInitializerResults.OnAbortCalls);
	REQUIRE(2 == GTLSInitializerResults.OnCompleteCalls);
	REQUIRE(7 == GetTLSValue());
	REQUIRE(1 == GTLSInitializerResults.InitializerCalls);
}

}  // namespace

TEST_CASE("InnerTransactions.NonTransactionalScope.TLSInitializers")
{
	// Function-local TLS is first reached from within each worker's outer
	// transaction. Unlike namespace TLS, it cannot be eagerly initialized as
	// the worker starts and accidentally avoid exercising the active outer.
	std::thread PODCommit([] { CheckTLSInitializer(true, [] AUTORTFM_ENABLE { return GetPODTLS(); }); });
	PODCommit.join();
	std::thread PODAbort([] { CheckTLSInitializer(false, [] AUTORTFM_ENABLE { return GetPODTLS(); }); });
	PODAbort.join();

	std::thread NonPODCommit([] { CheckTLSInitializer(true, [] AUTORTFM_ENABLE { return GetNonPODTLS().Value; }); });
	NonPODCommit.join();
	std::thread NonPODAbort([] { CheckTLSInitializer(false, [] AUTORTFM_ENABLE { return GetNonPODTLS().Value; }); });
	NonPODAbort.join();
}
