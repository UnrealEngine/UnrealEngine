// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM/Testing.h"
#include "AutoRTFMTestUtils.h"
#include "Catch2Includes.h"
#include "BuildMacros.h"

#include <string>
#include <tuple>
#include <vector>

#if AUTORTFM_EXCEPTIONS_ENABLED

TEST_CASE("Exceptions")
{
	// Tests are sensitive to retries. Disable for these tests.
	AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

	using EventList = std::vector<std::string>;
	EventList Events;

	auto Event = [&Events] AUTORTFM_ENABLE (std::string_view Event)
	{
		UE_AUTORTFM_OPEN
		{
			Events.push_back(std::string(Event));
		};
	};

	struct AUTORTFM_OPEN FScope
	{
		FScope(EventList& Events, const char* Name) : Events{Events}, Name{Name}
		{
			Events.push_back(std::string{Name});
		}
		~FScope()
		{
			Events.push_back(std::string{"End-"} + Name);
		}
		EventList& Events;
		char const* const Name;
	};
#define SCOPE(INDEX) FScope UE_AUTORTFM_CONCAT(Scope_, __COUNTER__){Events, INDEX}

	SECTION("Try(Transact())")
	{
		{
			SCOPE("Outer");
			try
			{
				SCOPE("Try");
				AutoRTFM::Testing::Commit([&]
				{
					SCOPE("Transact");
				});
			}
			catch (...)
			{
				SCOPE("Catch");
			}
		}

		const EventList Expected
		{
			"Outer",
			"Try",
			"Transact",
			"End-Transact",
			"End-Try",
			"End-Outer",
		};
		REQUIRE(Events == Expected);
	}

	SECTION("Try(Transact(Abort))")
	{
		{
			SCOPE("Outer");
			try
			{
				SCOPE("Try");
				AutoRTFM::Testing::Abort([&]
				{
					SCOPE("Transact");
					Event("Abort");
					AutoRTFM::AbortTransaction();
				});
			}
			catch (...)
			{
				SCOPE("Catch");
			}
		}

		const EventList Expected
		{
			"Outer",
			"Try",
			"Transact",
			"Abort",
			"End-Try",
			"End-Outer",
		};
		REQUIRE(Events == Expected);
	}

	SECTION("Try(Transact(Throw))")
	{
		{
			SCOPE("Outer");
			try
			{
				SCOPE("Try");
				AutoRTFM::Testing::Commit([&]
				{
					SCOPE("Transact");
					Event("Throw");
					throw(42);
				});
			}
			catch (int I)
			{
				SCOPE("Catch");
				REQUIRE(I == 42);
			}
		}

		const EventList Expected
		{
			"Outer",
			"Try",
			"Transact",
			"Throw",
			"End-Transact",
			"End-Try",
			"Catch",
			"End-Catch",
			"End-Outer",
		};
		REQUIRE(Events == Expected);
	}

	SECTION("Transact(Try(Throw))")
	{
		{
			SCOPE("Outer");
			AutoRTFM::Testing::Commit([&]
			{
				SCOPE("Transact");
				try
				{
					SCOPE("Try");
					Event("Throw");
					throw(42);
				}
				catch (int I)
				{
					SCOPE("Catch");
					REQUIRE(I == 42);
				}
			});
		}

		const EventList Expected
		{
			"Outer",
			"Transact",
			"Try",
			"Throw",
			"End-Try",
			"Catch",
			"End-Catch",
			"End-Transact",
			"End-Outer",
		};
		REQUIRE(Events == Expected);
	}

	SECTION("Transact(Try(Transact(Throw)))")
	{
		{
			SCOPE("Outer");
			AutoRTFM::Testing::Commit([&]
			{
				SCOPE("Transact-A");
				try
				{
					SCOPE("Try");
					AutoRTFM::Testing::Commit([&]
					{
						SCOPE("Transact-B");
						Event("Throw");
						throw(42);
					});
				}
				catch (int I)
				{
					SCOPE("Catch");
					REQUIRE(I == 42);
				}
			});
		}

		const EventList Expected
		{
			"Outer",
			"Transact-A",
			"Try",
			"Transact-B",
			"Throw",
			"End-Transact-B",
			"End-Try",
			"Catch",
			"End-Catch",
			"End-Transact-A",
			"End-Outer",
		};
		REQUIRE(Events == Expected);
	}
}

// ---------------------------------------------------------------------------
// Mode-observation + abort-revert tests for destructors during exception unwind.
//
// Each test creates a function in a specific mode that:
// 1. Constructs an RAII object whose destructor writes to memory and records
//    the observed mode (IsClosed).
// 2. Throws an exception.
//
// The caller wraps this in try/catch inside a transaction, then aborts.
// We verify:
// - The destructor ran (the write happened).
// - The destructor observed the correct mode (IsClosed).
// - For closed-mode destructors: the write IS reverted on abort.
// - For open-mode destructors: the write is NOT reverted on abort.
// ---------------------------------------------------------------------------

namespace
{

struct FModeRecorder
{
	int* WriteTarget;
	bool* ObservedIsClosed;

	~FModeRecorder()
	{
		if (WriteTarget)
		{
			*WriteTarget = 99;
		}
		if (ObservedIsClosed)
		{
			*ObservedIsClosed = AutoRTFM::IsClosed();
		}
	}
};

// Each function constructs an FModeRecorder locally so the destructor
// runs inside the function's mode during exception unwinding.

AUTORTFM_OPEN static void OpenThenThrow(int* WriteTarget, bool* ObservedIsClosed)
{
	FModeRecorder Recorder{WriteTarget, ObservedIsClosed};
	throw 42;
}

AUTORTFM_OPEN_NO_VALIDATION static void OpenNoSanitizeThenThrow(int* WriteTarget, bool* ObservedIsClosed)
{
	FModeRecorder Recorder{WriteTarget, ObservedIsClosed};
	throw 42;
}

[[clang::autortfm(autortfm_mode_internal)]] static void InternalThenThrow(int* WriteTarget, bool* ObservedIsClosed)
{
	FModeRecorder Recorder{WriteTarget, ObservedIsClosed};
	throw 42;
}

// Disable-mode throwing function. Called via OpenCallDisableThenThrow
// to avoid the compile error of calling a disabled function from enabled code.
AUTORTFM_DISABLE static void DisableThenThrow(int* WriteTarget, bool* ObservedIsClosed)
{
	FModeRecorder Recorder{WriteTarget, ObservedIsClosed};
	throw 42;
}

AUTORTFM_OPEN static void OpenCallDisableThenThrow(int* WriteTarget, bool* ObservedIsClosed)
{
	DisableThenThrow(WriteTarget, ObservedIsClosed);
}

AUTORTFM_OPEN static void AssignIntPointer(int* Pointer, int Value)
{
	*Pointer = Value;
}

} // anonymous namespace

TEST_CASE("Exceptions.DestructorModes")
{
	AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

	SECTION("Destructor in enable mode: closed=true")
	{
		int WriteTarget = 0;
		bool ObservedIsClosed = false;

		AutoRTFM::Transact([&]
		{
			try
			{
				// FModeRecorder constructed inline in the enable-mode lambda.
				// Its destructor runs in enable mode (closed) during unwind.
				FModeRecorder Recorder{&WriteTarget, &ObservedIsClosed};
				throw 42;
			}
			catch (...) {}
		});

		REQUIRE(ObservedIsClosed == true);
		// The destructor wrote 99 in closed code, and the transaction
		// committed, so the write is visible.
		REQUIRE(WriteTarget == 99);
	}

	SECTION("Destructor in open mode: closed=false, write NOT reverted on abort")
	{
		int WriteTarget = 0;
		bool ObservedIsClosed = false;

		AutoRTFM::Testing::Abort([&]
		{
			try
			{
				// FModeRecorder constructed inside OpenThenThrow (open mode).
				// Its destructor runs in open mode during unwind.
				OpenThenThrow(&WriteTarget, &ObservedIsClosed);
			}
			catch (...) {}
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(ObservedIsClosed == false);
		REQUIRE(WriteTarget == 99); // NOT reverted (open write).
	}

	SECTION("Destructor in open_no_sanitize mode: closed=false, write NOT reverted on abort")
	{
		int WriteTarget = 0;
		bool ObservedIsClosed = false;

		AutoRTFM::Testing::Abort([&]
		{
			try
			{
				OpenNoSanitizeThenThrow(&WriteTarget, &ObservedIsClosed);
			}
			catch (...) {}
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(ObservedIsClosed == false);
		REQUIRE(WriteTarget == 99); // NOT reverted (open write).
	}

	SECTION("Destructor in internal mode: closed=false, write NOT reverted on abort")
	{
		int WriteTarget = 0;
		bool ObservedIsClosed = false;

		AutoRTFM::Testing::Abort([&]
		{
			try
			{
				InternalThenThrow(&WriteTarget, &ObservedIsClosed);
			}
			catch (...) {}
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(ObservedIsClosed == false);
		REQUIRE(WriteTarget == 99); // NOT reverted (internal = open write).
	}

	SECTION("Destructor in disable mode: closed=false, write NOT reverted on abort")
	{
		int WriteTarget = 0;
		bool ObservedIsClosed = false;

		AutoRTFM::Testing::Abort([&]
		{
			try
			{
				// Call via an open wrapper to avoid compile error
				// (disabled functions can't be called from enabled code).
				OpenCallDisableThenThrow(&WriteTarget, &ObservedIsClosed);
			}
			catch (...) {}
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(ObservedIsClosed == false);
		REQUIRE(WriteTarget == 99); // NOT reverted (disable = open write).
	}
}

#if AUTORTFM_SANITIZER
TEST_CASE("Exceptions.Sanitizer")
{
	AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);
	AUTORTFM_SCOPED_SANITIZER_MODE_WARN();

	SECTION("Sanitizer re-enabled after exception through open_no_sanitize")
	{
		FCaptureWarningContext WarningContext;
		int I = 0;

		AutoRTFM::Transact([&]
		{
			I = 42; // Closed write.
			try
			{
				OpenNoSanitizeThenThrow(nullptr, nullptr);
			}
			catch (...) {}

			// After the catch, the sanitizer MUST be re-enabled.
			// This open write conflicts with I = 42, so it should warn.
			AssignIntPointer(&I, 24);
		});

		REQUIRE(WarningContext.HasWarningSubstring(AutoRTFMTestUtils::kMemoryModifiedInOpenWarning));
	}
}
#endif // AUTORTFM_SANITIZER

// ---------------------------------------------------------------------------
// Exceptions escaping call nests. The call nests live on the stack of Transact and CallClosedNest,
// and CallClosedNest has no RAII pop, so an exception escaping it must not leave a dangling nest behind.
// ---------------------------------------------------------------------------

TEST_CASE("Exceptions.CallNest")
{
	AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

	int Value = 0;
	bool bCaught = false;

	// Run after each section: the context must be fully usable again.
	auto RequireReusable = [&Value]
	{
		REQUIRE(AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::Idle);

		int Plain = 0;
		REQUIRE(AutoRTFM::Transact([&] { Plain = 1; }) == AutoRTFM::ETransactionResult::Committed);
		REQUIRE(Plain == 1);

		REQUIRE(AutoRTFM::Transact(
					[&]
					{
						Plain = 2;
						AutoRTFM::AbortTransaction();
					})
			== AutoRTFM::ETransactionResult::AbortedByRequest);
		REQUIRE(Plain == 1);

		// A cascading abort walks the call nest chain, so it would find any stale nest.
		int Cascade = 0;
		REQUIRE(AutoRTFM::Transact(
					[&]
					{
						Cascade = 1;
						AutoRTFM::Transact([&] { AutoRTFM::CascadingAbortTransaction(); });
					})
			== AutoRTFM::ETransactionResult::AbortedByCascadingAbort);
		REQUIRE(Cascade == 0);
	};

	SECTION("Transact(Open(Close(Throw))) caught outside")
	{
		try
		{
			AutoRTFM::Transact([&]
			{
				Value = 1;
				AutoRTFM::Open([&]
				{
					std::ignore = AutoRTFM::Close([&]
					{
						Value = 2;
						throw 42;
					});
				});
			});
		}
		catch (int I)
		{
			REQUIRE(I == 42);
			bCaught = true;
		}

		REQUIRE(bCaught);
		// The transaction is committed when the exception leaves it.
		REQUIRE(Value == 2);
		RequireReusable();
	}

	SECTION("Transact(Transact(Open(Close(Throw)))) caught outside")
	{
		try
		{
			AutoRTFM::Transact([&]
			{
				Value = 1;
				AutoRTFM::Transact([&]
				{
					Value = 2;
					AutoRTFM::Open([&]
					{
						std::ignore = AutoRTFM::Close([&]
						{
							Value = 3;
							throw 42;
						});
					});
				});
			});
		}
		catch (int I)
		{
			REQUIRE(I == 42);
			bCaught = true;
		}

		REQUIRE(bCaught);
		REQUIRE(Value == 3);
		RequireReusable();
	}

	SECTION("Transact(Try(Transact(Open(Close(Throw)))))")
	{
		int After = 0;
		AutoRTFM::Transact([&]
		{
			try
			{
				AutoRTFM::Transact([&]
				{
					Value = 2;
					AutoRTFM::Open([&]
					{
						std::ignore = AutoRTFM::Close([&]
						{
							Value = 3;
							throw 42;
						});
					});
				});
			}
			catch (int I)
			{
				bCaught = (I == 42);
			}
			After = 1;
		});

		REQUIRE(bCaught);
		REQUIRE(Value == 3);
		REQUIRE(After == 1);
		RequireReusable();
	}

	SECTION("Try(Transact(Transact(Throw)))")
	{
		try
		{
			AutoRTFM::Transact([&]
			{
				Value = 1;
				AutoRTFM::Transact([&]
				{
					Value = 2;
					throw 42;
				});
			});
		}
		catch (int I)
		{
			REQUIRE(I == 42);
			bCaught = true;
		}

		REQUIRE(bCaught);
		REQUIRE(Value == 2);
		RequireReusable();
	}

	SECTION("Handlers and allocations in a transaction that throws")
	{
		int* Allocated = nullptr;
		int NumOnCommit = 0;
		int NumOnAbort = 0;

		try
		{
			AutoRTFM::Transact([&]
			{
				Allocated = new int(5);
				AutoRTFM::OnCommit([&] { ++NumOnCommit; });
				AutoRTFM::OnAbort([&] { ++NumOnAbort; });
				AutoRTFM::Transact([&]
				{
					*Allocated = 6;
					AutoRTFM::OnCommit([&] { ++NumOnCommit; });
					AutoRTFM::OnAbort([&] { ++NumOnAbort; });
					throw 42;
				});
			});
		}
		catch (int I)
		{
			REQUIRE(I == 42);
			bCaught = true;
		}

		REQUIRE(bCaught);
		// Both transactions committed as the exception left them.
		REQUIRE(NumOnCommit == 2);
		REQUIRE(NumOnAbort == 0);
		REQUIRE(Allocated != nullptr);
		REQUIRE(*Allocated == 6);

		// A following transaction reusing the pooled state must not see stale handlers or allocations.
		int PlainCommit = 0;
		int PlainAbort = 0;
		REQUIRE(AutoRTFM::Transact([&]
				{
					AutoRTFM::OnCommit([&] { ++PlainCommit; });
					AutoRTFM::OnAbort([&] { ++PlainAbort; });
					*Allocated = 7;
				})
			== AutoRTFM::ETransactionResult::Committed);
		REQUIRE(NumOnCommit == 2);
		REQUIRE(NumOnAbort == 0);
		REQUIRE(PlainCommit == 1);
		REQUIRE(PlainAbort == 0);
		REQUIRE(*Allocated == 7);

		REQUIRE(AutoRTFM::Transact([&]
				{
					AutoRTFM::OnCommit([&] { ++PlainCommit; });
					AutoRTFM::OnAbort([&] { ++PlainAbort; });
					*Allocated = 8;
					AutoRTFM::AbortTransaction();
				})
			== AutoRTFM::ETransactionResult::AbortedByRequest);
		REQUIRE(NumOnCommit == 2);
		REQUIRE(NumOnAbort == 0);
		REQUIRE(PlainCommit == 1);
		REQUIRE(PlainAbort == 1);
		REQUIRE(*Allocated == 7);

		delete Allocated;
		RequireReusable();
	}
}

#endif // AUTORTFM_EXCEPTIONS_ENABLED
