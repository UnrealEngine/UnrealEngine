// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "Tests/ExpectedLogs.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"

DEFINE_LOG_CATEGORY_STATIC(LogExpectedLogsTest, Log, All);

namespace UE::Testing::ExpectedLogsTest
{

void LogWarnings(int32 Count)
{
	for (int32 Index = 0; Index < Count; ++Index)
	{
		UE_LOGF(LogExpectedLogsTest, Warning, "ExpectedLogs test: provoked warning %d", Index);
	}
}

} // namespace UE::Testing::ExpectedLogsTest

TEST_CASE("UE::Testing::ExpectedLogs::AroundACall")
{
	using namespace UE::Testing::ExpectedLogsTest;

	CHECK_LOG(LogExpectedLogsTest, Warning, TEXT("provoked warning"), LogWarnings(2));
	REQUIRE_LOG(LogExpectedLogsTest, Warning, TEXT("PROVOKED warning"), LogWarnings(1));
	CHECK_LOG_TIMES(LogExpectedLogsTest, Warning, TEXT("provoked warning"), 3, LogWarnings(3));
	{
		EXPECT_LOG(LogExpectedLogsTest, Warning, TEXT("provoked warning"));
		CHECK_NO_LOG(LogExpectedLogsTest, Error, TEXT("provoked warning"), LogWarnings(1));
	}
}

TEST_CASE("UE::Testing::ExpectedLogs::InABlock")
{
	using namespace UE::Testing::ExpectedLogsTest;

	EXPECT_LOG(LogExpectedLogsTest, Warning, TEXT("provoked warning 0"));
	EXPECT_LOG(LogExpectedLogsTest, Warning, TEXT("provoked warning 1"), FExpectedLogCount::Exactly(2));
	EXPECT_LOG(LogExpectedLogsTest, Warning, TEXT("provoked warning"), FExpectedLogCount::AtLeastOnce());
	EXPECT_LOG_ANY(LogExpectedLogsTest, Warning, TEXT("provoked warning 5"));
	EXPECT_NO_LOG(LogExpectedLogsTest, Error, TEXT("provoked warning"));

	LogWarnings(2);
	UE_LOGF(LogExpectedLogsTest, Warning, "ExpectedLogs test: provoked warning 1 again");
}

// The failures themselves are not provoked: CI would report them
TEST_CASE("UE::Testing::ExpectedLogs::FExpectedLogFailsWhenTheCountDoesNotAgree")
{
	using namespace UE::Testing::ExpectedLogsTest;

	FExpectedLogScope Twice(TEXT("LogExpectedLogsTest"), ELogVerbosity::Warning, TEXT("provoked warning"), FExpectedLogCount::Exactly(2));
	FExpectedLogScope Never(TEXT("LogExpectedLogsTest"), ELogVerbosity::Warning, TEXT("provoked warning"), FExpectedLogCount::Never());
	LogWarnings(1);

	CHECK_FALSE(Twice.HasExpectedCount());
	CHECK(Twice.Describe() == TEXT("Expected Warning log message in LogExpectedLogsTest matching 'provoked warning' with Contains match type 2 time(s), and it was logged 1 time(s)."));
	CHECK_FALSE(Never.HasExpectedCount());
	CHECK(Never.Describe() == TEXT("Expected no Warning log message in LogExpectedLogsTest matching 'provoked warning' with Contains match type, but it was logged 1 time(s)."));

	LogWarnings(1);
}

#endif
