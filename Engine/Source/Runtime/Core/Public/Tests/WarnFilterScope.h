// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Logging/LogVerbosity.h"
#include "Misc/ExpectedMessage.h"
#include "Templates/Function.h"
#include "Templates/PimplPtr.h"
#include "UObject/NameTypes.h"

struct FLogCategoryBase;

namespace UE::Testing::Private
{
	struct FWarnFilter;
	struct FExpectedLogEntry;
}

/**
 * Scope that captures and optionally filters display/warning/error log messages.
 *
 * Filtering expected warnings and errors during tests is necessary to avoid Horde flagging them as failures.
 *
 * Scopes may be nested and destroyed in any order. The most recent scope sees a message first; once one filters it,
 * the scopes created before it do not see it.
 */
struct FWarnFilterScope
{
	/**
	 * @param LogHandler Function to handle log messages. Returning true filters the message from the log output.
	 */
	CORE_API explicit FWarnFilterScope(TUniqueFunction<bool(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category)> LogHandler);

	FWarnFilterScope(const FWarnFilterScope&) = delete;
	FWarnFilterScope& operator=(const FWarnFilterScope&) = delete;

	CORE_API ~FWarnFilterScope();

private:
	TPimplPtr<UE::Testing::Private::FWarnFilter> Filter;
};

/** How many times a test expects a log line to be logged */
class FExpectedLogCount
{
public:
	/** Exactly Count times. Exactly(0) is the same as Never(). */
	static constexpr FExpectedLogCount Exactly(int32 Count)
	{
		return FExpectedLogCount(EKind::Exactly, Count);
	}

	static constexpr FExpectedLogCount Never()
	{
		return FExpectedLogCount(EKind::Exactly, 0);
	}

	static constexpr FExpectedLogCount AtLeastOnce()
	{
		return FExpectedLogCount(EKind::AtLeastOnce, 1);
	}

	/** Any number of times, including never */
	static constexpr FExpectedLogCount AnyNumber()
	{
		return FExpectedLogCount(EKind::AnyNumber, 0);
	}

	/** Whether a line logged Count times agrees with this */
	constexpr bool Matches(int32 Count) const
	{
		switch (Kind)
		{
		case EKind::Exactly:
			return Count == ExactCount;
		case EKind::AtLeastOnce:
			return Count > 0;
		default:
			return true;
		}
	}

	constexpr bool IsNever() const
	{
		return Kind == EKind::Exactly && ExactCount == 0;
	}

	/** For instance "at least once" or "2 time(s)" */
	CORE_API FString ToString() const;

private:
	enum class EKind : uint8
	{
		Exactly,
		AtLeastOnce,
		AnyNumber,
	};

	constexpr FExpectedLogCount(EKind InKind, int32 InExactCount)
		: Kind(InKind)
		, ExactCount(InExactCount)
	{
	}

	EKind Kind;
	int32 ExactCount;
};

/** How the pattern of an FExpectedLogScope is matched */
enum class EExpectedLogPattern : uint8
{
	/** Text the message contains, or with Exact is, ignoring case */
	Text,
	/** Regular expression the message matches, ignoring case. Needs ICU, which some test targets are built without. */
	Regex,
};

/**
 * Scope that counts the log lines a test expects, typically an error or a warning a negative test provokes on purpose,
 * and keeps them out of the log output.
 *
 * While the scope exists, a line logged with the given category and verbosity whose message matches the pattern is
 * counted, then treated as a Verbose line of its category: written as Verbose when the category logs Verbose lines,
 * and not written otherwise, so a log parser running over the output (Horde, for instance) does not report it.
 * Display, Warning and Error lines are filtered this way, which are the lines written through GWarn; lines of other
 * verbosities are counted and written as they were logged. Lines are counted on the thread which logs them, so the
 * count is current as soon as the code which logs returns.
 *
 * The pattern is matched as for the expected messages of automation tests (see
 * FAutomationTestBase::AddExpectedMessage), except that it is text rather than a regular expression by default.
 *
 * The scope does not fail the test itself: check HasExpectedCount(), or use the macros of Tests/ExpectedLogs.h, which
 * do.
 *
 * Scopes may be nested and destroyed in any order. Every scope a line matches counts it.
 */
struct FExpectedLogScope
{
	/**
	 * @param CategoryName   Category of the line, or NAME_None for any category. Its verbosity is looked up when the
	 *                       scope is constructed; with NAME_None, or a category which is not registered yet, matching
	 *                       lines are not written.
	 * @param Verbosity      Verbosity of the line, usually Error or Warning
	 * @param Pattern        What the message must match, see PatternType
	 * @param ExpectedCount  How many times the line is expected
	 * @param CompareType    Whether the pattern must match the whole message
	 * @param PatternType    Whether the pattern is text or a regular expression
	 */
	CORE_API FExpectedLogScope(FName CategoryName, ELogVerbosity::Type Verbosity, FStringView Pattern,
		FExpectedLogCount ExpectedCount = FExpectedLogCount::Exactly(1),
		EAutomationExpectedMessageFlags::MatchType CompareType = EAutomationExpectedMessageFlags::Contains,
		EExpectedLogPattern PatternType = EExpectedLogPattern::Text);

	/** Same as above, for a category the code can see */
	CORE_API FExpectedLogScope(const FLogCategoryBase& Category, ELogVerbosity::Type Verbosity, FStringView Pattern,
		FExpectedLogCount ExpectedCount = FExpectedLogCount::Exactly(1),
		EAutomationExpectedMessageFlags::MatchType CompareType = EAutomationExpectedMessageFlags::Contains,
		EExpectedLogPattern PatternType = EExpectedLogPattern::Text);

	/** The new scope takes over the counting; the moved from scope counts nothing */
	FExpectedLogScope(FExpectedLogScope&& Other) = default;

	FExpectedLogScope(const FExpectedLogScope&) = delete;
	FExpectedLogScope& operator=(const FExpectedLogScope&) = delete;
	FExpectedLogScope& operator=(FExpectedLogScope&&) = delete;

	CORE_API ~FExpectedLogScope();

	/** Number of matching lines logged so far */
	CORE_API int32 GetCount() const;

	/** Whether GetCount() agrees with the expected count */
	CORE_API bool HasExpectedCount() const;

	/**
	 * Describes the expectation and the count, for instance to report a count which does not agree: "Expected Warning
	 * log message in LogHttp matching 'failed' with Contains match type at least once, and it was logged 0 time(s)."
	 */
	CORE_API FString Describe() const;

private:
	TPimplPtr<UE::Testing::Private::FExpectedLogEntry> Entry;
};
