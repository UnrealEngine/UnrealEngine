// Copyright Epic Games, Inc. All Rights Reserved.

// These tests cover starting a transaction from a context that is currently in
// a non-transactional callback (on-commit, on-abort, on-complete or on-retry)
// or within a static local initializer. In each of these states the context is
// not `OnTrack`, so a new transaction is not treated as a nested child of the
// outer transaction. Instead it runs on a fresh FContext, behaving like an
// independent top-level transaction. This prevents any state from the inner
// transaction leaking into the outer transaction.

#include "AutoRTFM.h"
#include "AutoRTFM/Defines.h"
#include "AutoRTFM/Testing.h"
#include "AutoRTFMTestUtils.h"
#include "Catch2Includes.h"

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

TEST_CASE("InnerTransactions.InStaticLocalInitializer")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	struct AUTORTFM_ENABLE FRunOnFirstConstruction final
	{
		FRunOnFirstConstruction()
		{
			bStaticLocalInitializerRan = true;
			CheckInnerTransactions(AutoRTFM::EContextStatus::InStaticLocalInitializer);
		}
	};

	AutoRTFM::Testing::Commit([&]
	{
		// The first time this transaction runs, this static local is initialized.
		// Its initializer runs in the open with the context in the
		// InStaticLocalInitializer state.
		static FRunOnFirstConstruction RunOnce;
	});

	REQUIRE(bStaticLocalInitializerRan);
}
