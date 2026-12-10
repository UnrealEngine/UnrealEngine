// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that the pooled transaction objects, which are reused across transactions, do not
// carry any state (handlers, deferred pops, allocation tracking) from one transaction to the next.

#include "AutoRTFM.h"
#include "AutoRTFMTestUtils.h"
#include "MemoryStats.h"
#include "Catch2Includes.h"

#include <thread>
#include <utility>
#include <vector>

namespace
{

// The number of times each kind of handler was run.
struct FRunCounts
{
	int Commit = 0;
	int PreAbort = 0;
	int Abort = 0;

	bool operator==(const FRunCounts& Other) const
	{
		return Commit == Other.Commit && PreAbort == Other.PreAbort && Abort == Other.Abort;
	}
};

// A reference counting token. Handlers capture a copy of the token, which allows the tests to detect
// handlers that are destroyed late (or never) by looking at the number of live tokens. This is
// deliberately not a std::shared_ptr, as the atomic reference count is not allowed in transactions.
// The count is only ever modified from the open, as copies of the token are made both inside and outside
// of the transaction, and a rollback of the count would otherwise make it meaningless.
class FToken
{
public:
	FToken() = default;
	explicit FToken(int* InLive) : Live(InLive) { Increment(); }
	FToken(const FToken& Other) : Live(Other.Live) { Increment(); }
	FToken(FToken&& Other) : Live(Other.Live) { Other.Live = nullptr; }
	FToken& operator=(const FToken&) = delete;
	FToken& operator=(FToken&& Other)
	{
		std::swap(Live, Other.Live);
		return *this;
	}
	~FToken() { Decrement(); }

private:
	void Increment()
	{
		if (Live)
		{
			AutoRTFM::Open([&] { ++*Live; });
		}
	}
	void Decrement()
	{
		if (Live)
		{
			AutoRTFM::Open([&] { --*Live; });
		}
	}

	int* Live = nullptr;
};

// State shared with the handlers.
struct FFixture
{
	FRunCounts* Counts = nullptr;
	FToken Token;
};

int Key1 = 0;
int Key2 = 0;

// Handler installers. Each runs inside of a transaction.
void InstallOnCommit(FFixture& F)
{
	AutoRTFM::OnCommit([C = F.Counts, T = F.Token] { (void)T; C->Commit++; });
}
void InstallOnPreAbort(FFixture& F)
{
	AutoRTFM::OnPreAbort([C = F.Counts, T = F.Token] { (void)T; C->PreAbort++; });
}
void InstallOnAbort(FFixture& F)
{
	AutoRTFM::OnAbort([C = F.Counts, T = F.Token] { (void)T; C->Abort++; });
}
void PushCommit(FFixture& F, const void* Key)
{
	AutoRTFM::PushOnCommitHandler(Key, [C = F.Counts, T = F.Token] { (void)T; C->Commit++; });
}
void PushAbort(FFixture& F, const void* Key)
{
	AutoRTFM::PushOnAbortHandler(Key, [C = F.Counts, T = F.Token] { (void)T; C->Abort++; });
}

enum class EMode
{
	TopCommit,          // Transact{ Outer; Inner; }
	TopAbort,           // Transact{ Outer; Inner; Abort }
	NestedCommitCommit, // Transact{ Outer; Transact{ Inner }; }
	NestedCommitAbort,  // Transact{ Outer; Transact{ Inner }; Abort }
};

constexpr EMode AllModes[] = {EMode::TopCommit, EMode::TopAbort, EMode::NestedCommitCommit, EMode::NestedCommitAbort};

bool IsAbortMode(EMode Mode)
{
	return Mode == EMode::TopAbort || Mode == EMode::NestedCommitAbort;
}

bool IsNestedMode(EMode Mode)
{
	return Mode == EMode::NestedCommitCommit || Mode == EMode::NestedCommitAbort;
}

// A kind of handler use. Outer is run in the outer-most transaction, Inner in the nested transaction
// (or directly in the outer-most transaction for the top-level modes).
struct FKind
{
	const char* Name;
	void (*Outer)(FFixture&);
	void (*Inner)(FFixture&);
	FRunCounts ExpectedOnCommit; // Expected counts if the outer-most transaction commits.
	FRunCounts ExpectedOnAbort;  // Expected counts if the outer-most transaction aborts.
};

const FKind Kinds[] = {
	{"OnCommit",
		[](FFixture& F) { InstallOnCommit(F); },
		[](FFixture& F) { InstallOnCommit(F); },
		{2, 0, 0}, {0, 0, 0}},
	{"OnPreAbort",
		[](FFixture& F) { InstallOnPreAbort(F); },
		[](FFixture& F) { InstallOnPreAbort(F); },
		{0, 0, 0}, {0, 2, 0}},
	{"OnAbort",
		[](FFixture& F) { InstallOnAbort(F); },
		[](FFixture& F) { InstallOnAbort(F); },
		{0, 0, 0}, {0, 0, 2}},
	{"AllPlain",
		[](FFixture& F) { InstallOnCommit(F); InstallOnPreAbort(F); InstallOnAbort(F); },
		[](FFixture& F) { InstallOnCommit(F); InstallOnPreAbort(F); InstallOnAbort(F); },
		{2, 0, 0}, {0, 2, 2}},
	{"PushOnCommitHandler",
		[](FFixture& F) { PushCommit(F, &Key1); },
		[](FFixture& F) { PushCommit(F, &Key1); },
		{2, 0, 0}, {0, 0, 0}},
	{"PushOnCommitHandler_PopMatched",
		[](FFixture& F) { PushCommit(F, &Key1); },
		[](FFixture& F) { PushCommit(F, &Key1); AutoRTFM::PopOnCommitHandler(&Key1); },
		{1, 0, 0}, {0, 0, 0}},
	{"PushOnCommitHandler_PopForwarded",
		[](FFixture& F) { PushCommit(F, &Key1); },
		[](FFixture&) { AutoRTFM::PopOnCommitHandler(&Key1); },
		{0, 0, 0}, {0, 0, 0}},
	{"PushOnCommitHandler_PopAllForwarded",
		[](FFixture& F) { PushCommit(F, &Key1); PushCommit(F, &Key1); PushCommit(F, &Key2); },
		[](FFixture&) { AutoRTFM::PopAllOnCommitHandlers(&Key1); },
		{1, 0, 0}, {0, 0, 0}},
	{"PopOnCommitHandler_Unmatched",
		[](FFixture&) {},
		[](FFixture&) { AutoRTFM::PopOnCommitHandler(&Key1); },
		{0, 0, 0}, {0, 0, 0}},
	{"PopAllOnCommitHandlers_Unmatched",
		[](FFixture&) {},
		[](FFixture&) { AutoRTFM::PopAllOnCommitHandlers(&Key1); },
		{0, 0, 0}, {0, 0, 0}},
	{"PushOnAbortHandler",
		[](FFixture& F) { PushAbort(F, &Key1); },
		[](FFixture& F) { PushAbort(F, &Key1); },
		{0, 0, 0}, {0, 0, 2}},
	{"PushOnAbortHandler_PopMatched",
		[](FFixture& F) { PushAbort(F, &Key1); },
		[](FFixture& F) { PushAbort(F, &Key1); AutoRTFM::PopOnAbortHandler(&Key1); },
		{0, 0, 0}, {0, 0, 1}},
	{"PushOnAbortHandler_PopForwarded",
		[](FFixture& F) { PushAbort(F, &Key1); },
		[](FFixture&) { AutoRTFM::PopOnAbortHandler(&Key1); },
		{0, 0, 0}, {0, 0, 0}},
	{"PushOnAbortHandler_PopAllForwarded",
		[](FFixture& F) { PushAbort(F, &Key1); PushAbort(F, &Key1); PushAbort(F, &Key2); },
		[](FFixture&) { AutoRTFM::PopAllOnAbortHandlers(&Key1); },
		{0, 0, 0}, {0, 0, 1}},
	{"PopOnAbortHandler_Unmatched",
		[](FFixture&) {},
		[](FFixture&) { AutoRTFM::PopOnAbortHandler(&Key1); },
		{0, 0, 0}, {0, 0, 0}},
	{"PopAllOnAbortHandlers_Unmatched",
		[](FFixture&) {},
		[](FFixture&) { AutoRTFM::PopAllOnAbortHandlers(&Key1); },
		{0, 0, 0}, {0, 0, 0}},
};

struct FScenarioResult
{
	bool bCommitted = false;
	FRunCounts Counts;
	int LiveTokens = 0;
	FRunCounts CountsAfterPlain;
	int LiveTokensAfterPlain = 0;
	int PlainValue = 0;
};

// Runs the kind in the given mode, then runs a plain transaction on the (reused) transaction.
FScenarioResult RunScenario(const FKind& Kind, EMode Mode)
{
	FScenarioResult Result;
	FRunCounts Counts;
	int LiveTokens = 0;
	FFixture F;
	F.Counts = &Counts;
	F.Token = FToken(&LiveTokens);

	const bool bAbort = IsAbortMode(Mode);
	const bool bNested = IsNestedMode(Mode);

	const AutoRTFM::ETransactionResult TransactResult = AutoRTFM::Transact([&]
	{
		Kind.Outer(F);
		if (bNested)
		{
			AutoRTFM::Transact([&] { Kind.Inner(F); });
		}
		else
		{
			Kind.Inner(F);
		}
		if (bAbort)
		{
			AutoRTFM::AbortTransaction();
		}
	});

	Result.bCommitted = (TransactResult == AutoRTFM::ETransactionResult::Committed);
	Result.Counts = Counts;
	Result.LiveTokens = LiveTokens;

	// A plain transaction on the reused transaction must not run (or hold) anything stale.
	int Plain = 0;
	AutoRTFM::Transact([&] { Plain = 42; });
	Result.PlainValue = Plain;
	Result.CountsAfterPlain = Counts;
	Result.LiveTokensAfterPlain = LiveTokens;
	return Result;
}

void CheckScenario(const FKind& Kind, EMode Mode, const FScenarioResult& Result)
{
	const bool bAbort = IsAbortMode(Mode);
	const FRunCounts& Expected = bAbort ? Kind.ExpectedOnAbort : Kind.ExpectedOnCommit;

	REQUIRE(Result.bCommitted == !bAbort);
	REQUIRE(Result.Counts == Expected);
	// All the handlers must have been destroyed once Transact returns, leaving only the fixture's token.
	REQUIRE(Result.LiveTokens == 1);
	REQUIRE(Result.PlainValue == 42);
	REQUIRE(Result.CountsAfterPlain == Expected);
	REQUIRE(Result.LiveTokensAfterPlain == 1);
}

}  // anonymous namespace

TEST_CASE("TransactionReuse.Handlers")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	for (const FKind& Kind : Kinds)
	{
		for (const EMode Mode : AllModes)
		{
			CATCH_CAPTURE(Kind.Name, static_cast<int>(Mode));

			// Run twice back to back, so the second run starts on the transactions left by the first.
			CheckScenario(Kind, Mode, RunScenario(Kind, Mode));
			CheckScenario(Kind, Mode, RunScenario(Kind, Mode));
		}
	}
}

TEST_CASE("TransactionReuse.Handlers_Thread")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	for (const FKind& Kind : Kinds)
	{
		for (const EMode Mode : AllModes)
		{
			CATCH_CAPTURE(Kind.Name, static_cast<int>(Mode));

			// A fresh thread has a fresh thread state and transaction pools, which are
			// checked for outstanding items when the thread exits.
			FScenarioResult Result;
			std::thread Thread([&] { Result = RunScenario(Kind, Mode); });
			Thread.join();
			CheckScenario(Kind, Mode, Result);
		}
	}
}

TEST_CASE("TransactionReuse.AllKindsOnOneThread")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	// Every kind in every mode on the same thread, so each leaves a dirty (and then reset) transaction
	// for the next.
	std::vector<FScenarioResult> Results;
	std::thread Thread([&]
	{
		for (const FKind& Kind : Kinds)
		{
			for (const EMode Mode : AllModes)
			{
				Results.push_back(RunScenario(Kind, Mode));
			}
		}
	});
	Thread.join();

	size_t Index = 0;
	for (const FKind& Kind : Kinds)
	{
		for (const EMode Mode : AllModes)
		{
			CATCH_CAPTURE(Kind.Name, static_cast<int>(Mode));
			CheckScenario(Kind, Mode, Results[Index++]);
		}
	}
}

TEST_CASE("TransactionReuse.RetryNoStaleHandlers")
{
	// The first attempt installs handlers and then explicitly retries, so the retry path is exercised in
	// every retry mode of the test run. The handlers of the aborted attempt must be released, and the
	// committed attempt's OnCommit handlers must run exactly once.
	FRunCounts Counts;
	int LiveTokens = 0;
	int Attempts = 0;
	FFixture F;
	F.Counts = &Counts;
	F.Token = FToken(&LiveTokens);

	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
	{
		int Attempt = 0;
		AutoRTFM::Open([&] { Attempt = ++Attempts; });

		InstallOnCommit(F);
		PushCommit(F, &Key1);
		PushAbort(F, &Key2);
		AutoRTFM::Transact([&]
		{
			InstallOnCommit(F);
			PushCommit(F, &Key1);
			AutoRTFM::PopOnCommitHandler(&Key1);
		});

		if (Attempt == 1)
		{
			AutoRTFM::CascadingRetryTransaction();
		}
	});

	REQUIRE(Result == AutoRTFM::ETransactionResult::Committed);
	REQUIRE(Attempts >= 2);
	REQUIRE(Counts.Commit == 3);
	REQUIRE(Counts.PreAbort == 0);
	REQUIRE(LiveTokens == 1);

	int Plain = 0;
	AutoRTFM::Transact([&] { Plain = 1; });
	REQUIRE(Plain == 1);
	REQUIRE(Counts.Commit == 3);
	REQUIRE(LiveTokens == 1);
}

TEST_CASE("TransactionReuse.NewMemoryNotStale")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	// The first transaction allocates memory, which the transaction tracks as new memory (writes to
	// new memory are not recorded). Once the transaction has committed, the memory is no longer new.
	// If the tracker leaked into the reused transaction, the write in the aborted transaction would
	// not be rolled back.
	int* P = nullptr;
	REQUIRE(AutoRTFM::ETransactionResult::Committed == AutoRTFM::Transact([&] { P = new int(0); }));
	REQUIRE(P != nullptr);

	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
	{
		*P = 5;
		AutoRTFM::AbortTransaction();
	});

	REQUIRE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);
	REQUIRE(*P == 0);
	delete P;
}

TEST_CASE("TransactionReuse.NewMemoryNotStale_Nested")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	// As NewMemoryNotStale, but the memory is allocated by a nested transaction, whose tracker is merged
	// (copied) into the parent when the child commits. Both the child's and the parent's trackers must be reset.
	int* P = nullptr;
	REQUIRE(
		AutoRTFM::ETransactionResult::Committed ==
		AutoRTFM::Transact([&] { AutoRTFM::Transact([&] { P = new int(0); }); }));
	REQUIRE(P != nullptr);

	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
	{
		AutoRTFM::Transact([&] { *P = 4; });
		*P = 5;
		AutoRTFM::AbortTransaction();
	});

	REQUIRE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);
	REQUIRE(*P == 0);
	delete P;
}

TEST_CASE("TransactionReuse.NewMemoryNotStale_Thread")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	int* P = nullptr;
	int Value = -1;
	std::thread Thread([&]
	{
		AutoRTFM::Transact([&] { AutoRTFM::Transact([&] { P = new int(0); }); });
		AutoRTFM::Transact([&]
		{
			*P = 5;
			AutoRTFM::AbortTransaction();
		});
		Value = *P;
	});
	Thread.join();
	REQUIRE(Value == 0);
	delete P;
}

TEST_CASE("TransactionReuse.NewMemoryTrackerGrowth")
{
	AUTORTFM_SCOPED_DISABLE_RETRY();

	// Allocates enough memory in one transaction to grow the new memory tracker well past its initial
	// capacity. After the commit, the reused transaction must not treat that memory as new (so a write to it
	// is rolled back on abort), and nothing may leak once the allocations are freed.
	constexpr int Count = 100;
	int* Ptrs[Count] = {};

	// Warm up the pooled transaction, which retains the initial capacity of its new memory tracker and
	// write log. This must happen before measuring, so that only growth beyond the retained storage is measured.
	int* WarmUp = nullptr;
	AutoRTFM::Transact([&] { WarmUp = new int(0); });
	REQUIRE(WarmUp != nullptr);
	delete WarmUp;
	const size_t StartBytes = AutoRTFM::FMemoryStats::GetTotalBytesAllocated();

	REQUIRE(
		AutoRTFM::ETransactionResult::Committed ==
		AutoRTFM::Transact([&]
		{
			for (int I = 0; I < Count; I++)
			{
				Ptrs[I] = new int(I);
			}
		}));

	for (int I = 0; I < Count; I++)
	{
		REQUIRE(Ptrs[I] != nullptr);
		REQUIRE(*Ptrs[I] == I);
	}

	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
	{
		for (int I = 0; I < Count; I++)
		{
			*Ptrs[I] = -1;
		}
		AutoRTFM::AbortTransaction();
	});
	REQUIRE(Result == AutoRTFM::ETransactionResult::AbortedByRequest);
	for (int I = 0; I < Count; I++)
	{
		REQUIRE(*Ptrs[I] == I);
	}

	// A further committed transaction in the reused object, then free everything.
	REQUIRE(AutoRTFM::ETransactionResult::Committed == AutoRTFM::Transact([&] { *Ptrs[0] = 42; }));
	REQUIRE(*Ptrs[0] == 42);

	for (int I = 0; I < Count; I++)
	{
		delete Ptrs[I];
	}

	// Growing the tracker freed its retained initial storage, which is lazily allocated again by the next
	// transaction that allocates. Do that, so that the comparison is against the same steady state.
	AutoRTFM::Transact([&] { WarmUp = new int(0); });
	REQUIRE(WarmUp != nullptr);
	delete WarmUp;

	REQUIRE(AutoRTFM::FMemoryStats::GetTotalBytesAllocated() == StartBytes);
}
