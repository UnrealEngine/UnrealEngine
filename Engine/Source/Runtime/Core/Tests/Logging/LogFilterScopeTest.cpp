// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Logging/LogFilterScope.h"

#if WITH_TESTS

#include "Async/Async.h"
#include "Async/Future.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "HAL/CriticalSection.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/Optional.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "Misc/StringBuilder.h"
#include "Tests/TestHarnessAdapter.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogFilterScopeTesting, Log, All);

namespace UE::Testing::LogFilterScopeTest
{

/** Records the lines of the test category that GLog writes, as a log file would */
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
		if (Category == LogFilterScopeTesting.GetCategoryName())
		{
			FScopeLock Lock(&LinesLock);
			Lines.Emplace(Message);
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

	bool Contains(const TCHAR* Text) const
	{
		FScopeLock Lock(&LinesLock);
		return Lines.ContainsByPredicate([Text](const FString& Line) { return Line.Contains(Text); });
	}

private:
	mutable FCriticalSection LinesLock;
	TArray<FString> Lines;
};

static bool MessageContains(const FLogRecord& Record, const TCHAR* Text)
{
	TStringBuilder<256> Message;
	Record.FormatMessageTo(Message);
	return Message.ToView().Contains(Text);
}

/** Skips the records of the test category whose message contains "skip me", and counts the ones it is asked about */
static TUniqueFunction<ELogFilterResult (const FLogRecord&)> MakeSkipFilter(std::atomic<int32>& NumAsked)
{
	return [&NumAsked](const FLogRecord& Record)
	{
		if (Record.GetCategoryName() != LogFilterScopeTesting.GetCategoryName())
		{
			return ELogFilterResult::Log;
		}
		++NumAsked;
		return MessageContains(Record, TEXT("skip me")) ? ELogFilterResult::Skip : ELogFilterResult::Log;
	};
}

TEST_CASE_NAMED(FLogFilterScopeEntryPointsTest, "Core::Logging::LogFilterScope::EntryPoints", "[Core][SmokeFilter]")
{
	FCapturedLines Captured;
	std::atomic<int32> NumAsked = 0;
	{
		FLogFilterScope Scope(ELogFilterThreads::Calling, MakeSkipFilter(NumAsked));

		UE_LOGF(LogFilterScopeTesting, Log, "LogFilterScope UE_LOGF: skip me");
		UE_LOGFMT(LogFilterScopeTesting, Log, "LogFilterScope UE_LOGFMT: {Action}", "skip me");
		UE_LOGF(LogFilterScopeTesting, Warning, "LogFilterScope Warning: skip me");
		UE::Logging::DynamicLog(__FILE__, __LINE__, LogFilterScopeTesting.GetCategoryName(), ELogVerbosity::Log, nullptr, "LogFilterScope DynamicLog: %s", "skip me");
		CHECK(NumAsked == 4);

		UE_LOGF(LogFilterScopeTesting, Log, "LogFilterScope UE_LOGF: keep me");
		UE::Logging::DynamicLog(__FILE__, __LINE__, LogFilterScopeTesting.GetCategoryName(), ELogVerbosity::Log, nullptr, "LogFilterScope DynamicLog: keep me");
		CHECK(NumAsked == 6);

		// A record which the category suppresses is not logged, so the filter is not asked about it
		UE::Logging::DynamicLog(__FILE__, __LINE__, LogFilterScopeTesting.GetCategoryName(), ELogVerbosity::Verbose, nullptr, "LogFilterScope DynamicLog: suppressed");
		CHECK(NumAsked == 6);
	}

	UE_LOGF(LogFilterScopeTesting, Log, "LogFilterScope after the scope: skip me");
	CHECK(NumAsked == 6);

	CHECK_FALSE(Captured.Contains(TEXT("UE_LOGF: skip me")));
	CHECK_FALSE(Captured.Contains(TEXT("UE_LOGFMT: skip me")));
	CHECK_FALSE(Captured.Contains(TEXT("Warning: skip me")));
	CHECK_FALSE(Captured.Contains(TEXT("DynamicLog: skip me")));
	CHECK(Captured.Contains(TEXT("UE_LOGF: keep me")));
	CHECK(Captured.Contains(TEXT("DynamicLog: keep me")));
	CHECK(Captured.Contains(TEXT("after the scope: skip me")));
}

TEST_CASE_NAMED(FLogFilterScopeRecordTest, "Core::Logging::LogFilterScope::Record", "[Core][SmokeFilter]")
{
	// The record has its category whichever way it was logged
	int32 NumWithCategory = 0;
	FLogFilterScope Scope(ELogFilterThreads::Calling, [&NumWithCategory](const FLogRecord& Record)
	{
		if (Record.GetCategoryName() == LogFilterScopeTesting.GetCategoryName())
		{
			NumWithCategory += Record.GetCategory() == &LogFilterScopeTesting && Record.GetVerbosity() == ELogVerbosity::Log;
			return ELogFilterResult::Skip;
		}
		return ELogFilterResult::Log;
	});

	UE_LOGF(LogFilterScopeTesting, Log, "LogFilterScope record");
	UE::Logging::DynamicLog(__FILE__, __LINE__, LogFilterScopeTesting.GetCategoryName(), ELogVerbosity::Log, nullptr, "LogFilterScope record");
	CHECK(NumWithCategory == 2);
}

TEST_CASE_NAMED(FLogFilterScopeThreadsTest, "Core::Logging::LogFilterScope::Threads", "[Core][SmokeFilter]")
{
	const auto LogOnAnotherThread = [](const ANSICHAR* Section)
	{
		Async(EAsyncExecution::Thread, [Section]
		{
			UE_LOGF(LogFilterScopeTesting, Log, "LogFilterScope from another thread (%s): skip me", Section);
		}).Wait();
	};

	std::atomic<int32> NumAsked = 0;

	SECTION("Calling")
	{
		FCapturedLines Captured;
		FLogFilterScope Scope(ELogFilterThreads::Calling, MakeSkipFilter(NumAsked));
		LogOnAnotherThread("Calling");
		CHECK(NumAsked == 0);
		CHECK(Captured.Contains(TEXT("from another thread (Calling): skip me")));
	}

	SECTION("All")
	{
		FCapturedLines Captured;
		FLogFilterScope Scope(ELogFilterThreads::All, MakeSkipFilter(NumAsked));
		LogOnAnotherThread("All");
		UE_LOGF(LogFilterScopeTesting, Log, "LogFilterScope from this thread: skip me");
		CHECK(NumAsked == 2);
		CHECK_FALSE(Captured.Contains(TEXT("from another thread (All): skip me")));
		CHECK_FALSE(Captured.Contains(TEXT("from this thread: skip me")));
	}
}

TEST_CASE_NAMED(FLogFilterScopeOrderTest, "Core::Logging::LogFilterScope::Order", "[Core][SmokeFilter]")
{
	std::atomic<int32> NumAskedAll = 0;
	std::atomic<int32> NumAskedFirst = 0;
	std::atomic<int32> NumAskedSecond = 0;

	// The filters for the calling thread are asked before the ones for every thread, the most recent first
	TOptional<FLogFilterScope> First(InPlace, ELogFilterThreads::Calling, MakeSkipFilter(NumAskedFirst));
	TOptional<FLogFilterScope> All(InPlace, ELogFilterThreads::All, MakeSkipFilter(NumAskedAll));
	TOptional<FLogFilterScope> Second(InPlace, ELogFilterThreads::Calling, MakeSkipFilter(NumAskedSecond));

	UE_LOGF(LogFilterScopeTesting, Log, "LogFilterScope order: skip me");
	CHECK(NumAskedSecond == 1);
	CHECK(NumAskedFirst == 0);
	CHECK(NumAskedAll == 0);

	// A record that no filter skips is seen by every filter
	FCapturedLines Captured;
	UE_LOGF(LogFilterScopeTesting, Log, "LogFilterScope order: keep me");
	CHECK(NumAskedSecond == 2);
	CHECK(NumAskedFirst == 1);
	CHECK(NumAskedAll == 1);
	CHECK(Captured.Contains(TEXT("order: keep me")));

	// Scopes are destroyed in any order
	First.Reset();
	UE_LOGF(LogFilterScopeTesting, Log, "LogFilterScope order: skip me");
	CHECK(NumAskedSecond == 3);

	Second.Reset();
	UE_LOGF(LogFilterScopeTesting, Log, "LogFilterScope order: skip me");
	CHECK(NumAskedSecond == 3);
	CHECK(NumAskedFirst == 1);
	CHECK(NumAskedAll == 2);

	All.Reset();
	UE_LOGF(LogFilterScopeTesting, Log, "LogFilterScope order: no filter is left");
	CHECK(NumAskedAll == 2);
	CHECK(Captured.Contains(TEXT("order: no filter is left")));
	CHECK_FALSE(Captured.Contains(TEXT("skip me")));
}

TEST_CASE_NAMED(FLogFilterScopeLogFromFilterTest, "Core::Logging::LogFilterScope::LogFromFilter", "[Core][SmokeFilter]")
{
	FCapturedLines Captured;
	int32 NumAsked = 0;
	FLogFilterScope Scope(ELogFilterThreads::All, [&NumAsked](const FLogRecord& Record)
	{
		if (Record.GetCategoryName() != LogFilterScopeTesting.GetCategoryName())
		{
			return ELogFilterResult::Log;
		}
		++NumAsked;
		UE_LOGF(LogFilterScopeTesting, Log, "LogFilterScope logged by the filter");
		return ELogFilterResult::Skip;
	});

	UE_LOGF(LogFilterScopeTesting, Log, "LogFilterScope logged by the test");
	CHECK(NumAsked == 1);
	CHECK(Captured.Contains(TEXT("logged by the filter")));
	CHECK_FALSE(Captured.Contains(TEXT("logged by the test")));
}

} // UE::Testing::LogFilterScopeTest

#endif // WITH_TESTS
