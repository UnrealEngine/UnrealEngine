// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "Tests/WarnFilterScope.h"
#include "Async/Async.h"
#include "Async/Future.h"
#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/FeedbackContext.h"
#include "Misc/Optional.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "Templates/UniquePtr.h"

#include <atomic>

DECLARE_LOG_CATEGORY_EXTERN(LogTesting, Log, All);
DEFINE_LOG_CATEGORY(LogTesting);

TEST_CASE("UE::Testing::WarnFilterScope")
{
	bool bFiltered = false;
	FWarnFilterScope _([&bFiltered](const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category)
		{
			bFiltered = FCString::Strcmp(Message, TEXT("Test Message")) == 0 && Verbosity == ELogVerbosity::Type::Warning && Category == TEXT("LogTesting");
			return bFiltered;
		});
	UE_LOGF(LogTesting, Warning, "Test Message");
	CHECK(bFiltered);
}

namespace UE::Testing::WarnFilterScopeTest
{

/** Records the lines GLog writes, as a log file would */
class FCapturedLines final : public FOutputDevice
{
public:
	FCapturedLines()
	{
		GLog->AddOutputDevice(this);
	}

	~FCapturedLines()
	{
		GLog->RemoveOutputDevice(this);
	}

	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (Category == LogTesting.GetCategoryName())
		{
			FScopeLock Lock(&LinesLock);
			Lines.Add({ Message, ELogVerbosity::Type(Verbosity & ELogVerbosity::VerbosityMask) });
		}
	}

	virtual bool CanBeUsedOnAnyThread() const override
	{
		return true;
	}

	virtual bool CanBeUsedOnMultipleThreads() const override
	{
		return true;
	}

	/** Verbosity the line containing the text was written with, or NoLogging if it was not written */
	ELogVerbosity::Type Find(const TCHAR* Text) const
	{
		FScopeLock Lock(&LinesLock);
		for (const FLine& Line : Lines)
		{
			if (Line.Message.Contains(Text))
			{
				return Line.Verbosity;
			}
		}
		return ELogVerbosity::NoLogging;
	}

private:
	struct FLine
	{
		FString Message;
		ELogVerbosity::Type Verbosity;
	};

	mutable FCriticalSection LinesLock;
	TArray<FLine> Lines;
};

/** Restores the verbosity of the test category */
struct FCategoryVerbosityScope
{
	explicit FCategoryVerbosityScope(ELogVerbosity::Type Verbosity)
	{
		LogTesting.SetVerbosity(Verbosity);
	}

	~FCategoryVerbosityScope()
	{
		LogTesting.SetVerbosity(ELogVerbosity::Log);
	}
};

} // namespace UE::Testing::WarnFilterScopeTest

TEST_CASE("UE::Testing::WarnFilterScope::DestroyedInAnyOrder")
{
	FFeedbackContext* const OriginalWarn = GWarn;
	int32 FirstCount = 0;
	int32 SecondCount = 0;

	TArray<TUniquePtr<FWarnFilterScope>> Scopes;
	Scopes.Add(MakeUnique<FWarnFilterScope>([&FirstCount](const TCHAR* Message, ELogVerbosity::Type, const FName&)
		{
			const bool bMatch = FCString::Strstr(Message, TEXT("DestroyedInAnyOrder")) != nullptr;
			FirstCount += bMatch;
			return bMatch;
		}));
	Scopes.Add(MakeUnique<FWarnFilterScope>([&SecondCount](const TCHAR* Message, ELogVerbosity::Type, const FName&)
		{
			const bool bMatch = FCString::Strstr(Message, TEXT("DestroyedInAnyOrder")) != nullptr;
			SecondCount += bMatch;
			return bMatch;
		}));

	// The most recent scope filters the line first
	UE_LOGF(LogTesting, Warning, "DestroyedInAnyOrder 1");
	CHECK(FirstCount == 0);
	CHECK(SecondCount == 1);

	// TArray destroys its elements in index order: the first scope goes first
	Scopes.RemoveAt(0);
	UE_LOGF(LogTesting, Warning, "DestroyedInAnyOrder 2");
	CHECK(SecondCount == 2);

	Scopes.Reset();
	CHECK(GWarn == OriginalWarn);
}

TEST_CASE("UE::Testing::ExpectedLogScope::WrapsGWarnOnlyWhileAScopeExists")
{
	FFeedbackContext* const OriginalWarn = GWarn;
	{
		FExpectedLogScope First(LogTesting, ELogVerbosity::Warning, TEXT("not logged"), FExpectedLogCount::AnyNumber());
		CHECK(GWarn != OriginalWarn);
		{
			FExpectedLogScope Second(LogTesting, ELogVerbosity::Error, TEXT("not logged"), FExpectedLogCount::AnyNumber());
		}
		CHECK(GWarn != OriginalWarn);
	}
	CHECK(GWarn == OriginalWarn);
}

namespace UE::Testing::WarnFilterScopeTest
{

/** Counts the lines it is given, and keeps them out of the log */
class FCountingContext final : public FFeedbackContext
{
public:
	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		++NumLines;
	}

	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category, double Time) override
	{
		++NumLines;
	}

	virtual void SerializeRecord(const UE::FLogRecord& Record) override
	{
		++NumLines;
	}

	std::atomic<int32> NumLines = 0;
};

} // namespace UE::Testing::WarnFilterScopeTest

TEST_CASE("UE::Testing::ExpectedLogScope::WritesToTheContextInUseWhenTheLineIsLogged")
{
	using namespace UE::Testing::WarnFilterScopeTest;

	FCountingContext Sink;
	UE::FFeedbackContextScope SinkScope(&Sink, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);

	// The scope is made while a context is in use which is destroyed before the scope is
	TOptional<FCountingContext> Early(InPlace);
	TOptional<UE::FFeedbackContextScope> EarlyScope(InPlace, &Early.GetValue(), UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);
	FExpectedLogScope Expected(LogTesting, ELogVerbosity::Warning, TEXT("expected warning"), FExpectedLogCount::AnyNumber());

	UE_LOGF(LogTesting, Warning, "ExpectedLogScope test: written to the early context");
	CHECK(Early->NumLines == 1);
	CHECK(Sink.NumLines == 0);

	EarlyScope.Reset();
	Early.Reset();
	UE_LOGF(LogTesting, Warning, "ExpectedLogScope test: written to the sink");
	CHECK(Sink.NumLines == 1);

	// A feedback context scope made after the scope sees the lines before the scope does
	{
		FCountingContext Late;
		UE::FFeedbackContextScope LateScope(&Late, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);
		UE_LOGF(LogTesting, Warning, "ExpectedLogScope test: expected warning");
		CHECK(Late.NumLines == 1);
		CHECK(Expected.GetCount() == 0);
	}

	UE_LOGF(LogTesting, Warning, "ExpectedLogScope test: expected warning");
	CHECK(Expected.GetCount() == 1);
	CHECK(Sink.NumLines == 1);
}

TEST_CASE("UE::Testing::ExpectedLogScope::DestroyedBeforeAScopeMadeAfterIt")
{
	using namespace UE::Testing::WarnFilterScopeTest;

	FFeedbackContext* const OriginalWarn = GWarn;
	{
		FCountingContext Sink;
		UE::FFeedbackContextScope SinkScope(&Sink, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);

		TOptional<FExpectedLogScope> Expected(InPlace, LogTesting, ELogVerbosity::Warning, TEXT("not logged"), FExpectedLogCount::AnyNumber());
		FCountingContext Late;
		UE::FFeedbackContextScope LateScope(&Late, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);

		Expected.Reset();
		CHECK(GWarn == &Late);

		// The wrapper of the scope is gone from under the late context
		UE::FOutputDeviceBeneathFeedbackContext BeneathLate(Late);
		BeneathLate.Serialize(TEXT("ExpectedLogScope test: written beneath the late context"), ELogVerbosity::Display, NAME_None);
		CHECK(Sink.NumLines == 1);
		CHECK(Late.NumLines == 0);
	}
	CHECK(GWarn == OriginalWarn);
}

TEST_CASE("UE::Testing::ExpectedLogScope::ScopesOnSeveralThreads")
{
	using namespace UE::Testing::WarnFilterScopeTest;

	FFeedbackContext* const OriginalWarn = GWarn;
	{
		FCountingContext Sink;
		UE::FFeedbackContextScope SinkScope(&Sink, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);

		// The wrapper of the scopes is installed and removed many times, while lines are logged through it
		constexpr int32 NumThreads = 4;
		constexpr int32 NumScopesPerThread = 500;
		std::atomic<int32> NumMiscounted = 0;
		TArray<TFuture<void>> Threads;
		for (int32 ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
		{
			Threads.Add(Async(EAsyncExecution::Thread, [ThreadIndex, &NumMiscounted]
				{
					const FString Pattern = FString::Printf(TEXT("thread %d logs this"), ThreadIndex);
					for (int32 Index = 0; Index < NumScopesPerThread; ++Index)
					{
						FExpectedLogScope Expected(LogTesting, ELogVerbosity::Warning, Pattern);
						UE_LOGF(LogTesting, Warning, "ExpectedLogScope test: thread %d logs this", ThreadIndex);
						NumMiscounted += Expected.GetCount() != 1;
					}
				}));
		}
		for (TFuture<void>& Thread : Threads)
		{
			Thread.Wait();
		}

		CHECK(NumMiscounted == 0);
		CHECK(Sink.NumLines == 0);
		CHECK(GWarn == &Sink);
	}
	CHECK(GWarn == OriginalWarn);
}

TEST_CASE("UE::Testing::ExpectedLogScope::CountsMatchingLineWrittenAsVerbose")
{
	using namespace UE::Testing::WarnFilterScopeTest;

	ELogVerbosity::Type ExpectedVerbosity = ELogVerbosity::NoLogging;
	TUniquePtr<FCategoryVerbosityScope> CategoryVerbosity;
	SECTION("Not written when the category does not log Verbose lines")
	{
		CategoryVerbosity = MakeUnique<FCategoryVerbosityScope>(ELogVerbosity::Log);
	}
	SECTION("Written as Verbose when the category logs Verbose lines")
	{
		CategoryVerbosity = MakeUnique<FCategoryVerbosityScope>(ELogVerbosity::Verbose);
		ExpectedVerbosity = ELogVerbosity::Verbose;
	}

	FCapturedLines Captured;
	{
		// Matched case insensitively, anywhere in the message
		FExpectedLogScope Expected(LogTesting, ELogVerbosity::Error, TEXT("ked FAILURE"));
		UE_LOGF(LogTesting, Error, "ExpectedLogScope test: provoked failure");
		CHECK(Expected.GetCount() == 1);
		CHECK(Expected.HasExpectedCount());
	}

	CHECK(Captured.Find(TEXT("ExpectedLogScope test: provoked failure")) == ExpectedVerbosity);
}

TEST_CASE("UE::Testing::ExpectedLogScope::KeepsOtherLines")
{
	using namespace UE::Testing::WarnFilterScopeTest;

	FCapturedLines Captured;
	{
		FExpectedLogScope Expected(LogTesting, ELogVerbosity::Warning, TEXT("expected warning"), FExpectedLogCount::AnyNumber());
		UE_LOGF(LogTesting, Display, "ExpectedLogScope test: other line");
		CHECK(Expected.GetCount() == 0);
	}

	CHECK(Captured.Find(TEXT("ExpectedLogScope test: other line")) == ELogVerbosity::Display);
}

TEST_CASE("UE::Testing::ExpectedLogScope::CountsLinesBelowDisplayWithoutFilteringThem")
{
	using namespace UE::Testing::WarnFilterScopeTest;

	FCapturedLines Captured;
	{
		FExpectedLogScope Expected(TEXT("LogTesting"), ELogVerbosity::Log, TEXT("line logged to GLog"));
		UE_LOGF(LogTesting, Log, "ExpectedLogScope test: line logged to GLog");
		CHECK(Expected.GetCount() == 1);
	}

	CHECK(Captured.Find(TEXT("ExpectedLogScope test: line logged to GLog")) == ELogVerbosity::Log);
}

TEST_CASE("UE::Testing::ExpectedLogScope::CountsLinesFromOtherThreads")
{
	FExpectedLogScope Expected(LogTesting, ELogVerbosity::Warning, TEXT("from a worker thread"), FExpectedLogCount::Exactly(3));
	Async(EAsyncExecution::Thread, []
		{
			for (int32 Index = 0; Index < 3; ++Index)
			{
				UE_LOGF(LogTesting, Warning, "ExpectedLogScope test: provoked warning %d from a worker thread", Index);
			}
		}).Wait();

	CHECK(Expected.GetCount() == 3);
	CHECK(Expected.HasExpectedCount());
}

TEST_CASE("UE::Testing::ExpectedLogScope::ExpectedCounts")
{
	FExpectedLogScope Once(LogTesting, ELogVerbosity::Warning, TEXT("counted warning"));
	FExpectedLogScope AtLeastOnce(LogTesting, ELogVerbosity::Warning, TEXT("counted warning"), FExpectedLogCount::AtLeastOnce());
	FExpectedLogScope Never(LogTesting, ELogVerbosity::Warning, TEXT("counted warning"), FExpectedLogCount::Never());
	FExpectedLogScope AnyNumber(LogTesting, ELogVerbosity::Warning, TEXT("counted warning"), FExpectedLogCount::AnyNumber());
	FExpectedLogScope NotLogged(LogTesting, ELogVerbosity::Warning, TEXT("line which is not logged"), FExpectedLogCount::AnyNumber());
	FExpectedLogScope OtherVerbosity(LogTesting, ELogVerbosity::Error, TEXT("counted warning"), FExpectedLogCount::AnyNumber());
	FExpectedLogScope Exact(LogTesting, ELogVerbosity::Warning, TEXT("expectedlogscope test: COUNTED warning"), FExpectedLogCount::Exactly(1), EAutomationExpectedMessageFlags::Exact);
	FExpectedLogScope ExactNeedsTheWholeMessage(LogTesting, ELogVerbosity::Warning, TEXT("counted warning"), FExpectedLogCount::AnyNumber(), EAutomationExpectedMessageFlags::Exact);

	CHECK_FALSE(Once.HasExpectedCount());
	CHECK_FALSE(AtLeastOnce.HasExpectedCount());
	CHECK(AnyNumber.HasExpectedCount());
	CHECK(Never.HasExpectedCount());

	UE_LOGF(LogTesting, Warning, "ExpectedLogScope test: counted warning");

	// Every scope the line matches counts it
	CHECK(Once.GetCount() == 1);
	CHECK(AtLeastOnce.GetCount() == 1);
	CHECK(AnyNumber.GetCount() == 1);
	CHECK(Once.HasExpectedCount());
	CHECK(AtLeastOnce.HasExpectedCount());
	CHECK_FALSE(Never.HasExpectedCount());
	CHECK(NotLogged.GetCount() == 0);
	CHECK(OtherVerbosity.GetCount() == 0);
	CHECK(Exact.GetCount() == 1);
	CHECK(ExactNeedsTheWholeMessage.GetCount() == 0);

	UE_LOGF(LogTesting, Warning, "ExpectedLogScope test: counted warning");
	CHECK_FALSE(Once.HasExpectedCount());
	CHECK(AtLeastOnce.HasExpectedCount());
	CHECK(Once.Describe() == TEXT("Expected Warning log message in LogTesting matching 'counted warning' with Contains match type 1 time(s), and it was logged 2 time(s)."));

	CHECK(AtLeastOnce.Describe() == TEXT("Expected Warning log message in LogTesting matching 'counted warning' with Contains match type at least once, and it was logged 2 time(s)."));

	// The scopes are destroyed without a check: only the macros built on them fail a test
}

// Regular expressions need ICU
#if UE_ENABLE_ICU
TEST_CASE("UE::Testing::ExpectedLogScope::RegexPattern")
{
	FExpectedLogScope Expected(LogTesting, ELogVerbosity::Warning, TEXT("request [0-9]+ failed"), FExpectedLogCount::Exactly(1), EAutomationExpectedMessageFlags::Contains, EExpectedLogPattern::Regex);
	UE_LOGF(LogTesting, Warning, "ExpectedLogScope test: request 42 failed");
	CHECK(Expected.GetCount() == 1);
}
#endif

TEST_CASE("UE::Testing::ExpectedLogCount")
{
	STATIC_CHECK(FExpectedLogCount::Exactly(2).Matches(2));
	STATIC_CHECK_FALSE(FExpectedLogCount::Exactly(2).Matches(1));
	STATIC_CHECK(FExpectedLogCount::Never().Matches(0));
	STATIC_CHECK_FALSE(FExpectedLogCount::Never().Matches(1));
	STATIC_CHECK(FExpectedLogCount::Exactly(0).IsNever());
	STATIC_CHECK_FALSE(FExpectedLogCount::AtLeastOnce().Matches(0));
	STATIC_CHECK(FExpectedLogCount::AtLeastOnce().Matches(3));
	STATIC_CHECK(FExpectedLogCount::AnyNumber().Matches(0));
	STATIC_CHECK_FALSE(FExpectedLogCount::AnyNumber().IsNever());
	CHECK(FExpectedLogCount::Exactly(2).ToString() == TEXT("2 time(s)"));
	CHECK(FExpectedLogCount::Never().ToString() == TEXT("never"));
}

TEST_CASE("UE::Testing::ExpectedLogScope::MovedScopeKeepsCounting")
{
	FExpectedLogScope Original(LogTesting, ELogVerbosity::Warning, TEXT("moved scope"));
	FExpectedLogScope Moved(MoveTemp(Original));
	UE_LOGF(LogTesting, Warning, "ExpectedLogScope test: moved scope");
	CHECK(Moved.GetCount() == 1);
	CHECK(Original.GetCount() == 0);
	CHECK(Original.HasExpectedCount());
}

TEST_CASE("UE::Testing::ExpectedLogScope::FlagsOfGWarnStayWhileAScopeExists")
{
	// The scope only takes the lines: the flags are the ones of GWarn before, during and after it
	const bool bOriginalTreatWarningsAsErrors = GWarn->TreatWarningsAsErrors;
	{
		FExpectedLogScope Expected(LogTesting, ELogVerbosity::Warning, TEXT("not logged"), FExpectedLogCount::AnyNumber());
		CHECK(GWarn->TreatWarningsAsErrors == bOriginalTreatWarningsAsErrors);
		GWarn->TreatWarningsAsErrors = !bOriginalTreatWarningsAsErrors;
	}
	CHECK(GWarn->TreatWarningsAsErrors == !bOriginalTreatWarningsAsErrors);
	GWarn->TreatWarningsAsErrors = bOriginalTreatWarningsAsErrors;
}

#endif
