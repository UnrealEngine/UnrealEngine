// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/StringConv.h"
#include "Tests/WarnFilterScope.h"

#include <exception>
#include <string>

/**
 * Macros which check the log lines a test expects, typically the errors and warnings a negative test provokes on
 * purpose. A matching line is counted and kept out of the test output (see FExpectedLogScope), so CI does not report
 * it, and the test fails when the count does not agree with what was expected.
 *
 * Category is the name of the log category, Verbosity the name of the verbosity (Error, Warning, ...), and Pattern a
 * TCHAR string the message must contain, ignoring case.
 */

// checks that the call logs a matching line at least once
#define CHECK_LOG(Category, Verbosity, Pattern, ...) INTERNAL_UE_EXPECT_LOG( "CHECK_LOG", Catch::ResultDisposition::ContinueOnFailure, Category, Verbosity, Pattern, ::FExpectedLogCount::AtLeastOnce(), #__VA_ARGS__, __VA_ARGS__ )

// requires that the call logs a matching line at least once
#define REQUIRE_LOG(Category, Verbosity, Pattern, ...) INTERNAL_UE_EXPECT_LOG( "REQUIRE_LOG", Catch::ResultDisposition::Normal, Category, Verbosity, Pattern, ::FExpectedLogCount::AtLeastOnce(), #__VA_ARGS__, __VA_ARGS__ )

// checks that the call logs a matching line exactly Times times
#define CHECK_LOG_TIMES(Category, Verbosity, Pattern, Times, ...) INTERNAL_UE_EXPECT_LOG( "CHECK_LOG_TIMES", Catch::ResultDisposition::ContinueOnFailure, Category, Verbosity, Pattern, ::FExpectedLogCount::Exactly(Times), #__VA_ARGS__, __VA_ARGS__ )

// checks that the call does not log a matching line
#define CHECK_NO_LOG(Category, Verbosity, Pattern, ...) INTERNAL_UE_EXPECT_LOG( "CHECK_NO_LOG", Catch::ResultDisposition::ContinueOnFailure, Category, Verbosity, Pattern, ::FExpectedLogCount::Never(), #__VA_ARGS__, __VA_ARGS__ )

// until the end of the enclosing block, expects one matching line, or the given FExpectedLogCount
#define EXPECT_LOG(Category, Verbosity, Pattern, ...) 	::UE::LowLevelTests::FExpectedLog UE_JOIN(ExpectedLog, __LINE__)(::FExpectedLogScope(TEXT(#Category), ::ELogVerbosity::Verbosity, Pattern, ##__VA_ARGS__), CATCH_INTERNAL_LINEINFO, "EXPECT_LOG")

// until the end of the enclosing block, allows any number of matching lines, including none
#define EXPECT_LOG_ANY(Category, Verbosity, Pattern) 	::UE::LowLevelTests::FExpectedLog UE_JOIN(ExpectedLog, __LINE__)(::FExpectedLogScope(TEXT(#Category), ::ELogVerbosity::Verbosity, Pattern, ::FExpectedLogCount::AnyNumber()), CATCH_INTERNAL_LINEINFO, "EXPECT_LOG_ANY")

// until the end of the enclosing block, expects no matching line
#define EXPECT_NO_LOG(Category, Verbosity, Pattern) 	::UE::LowLevelTests::FExpectedLog UE_JOIN(ExpectedLog, __LINE__)(::FExpectedLogScope(TEXT(#Category), ::ELogVerbosity::Verbosity, Pattern, ::FExpectedLogCount::Never()), CATCH_INTERNAL_LINEINFO, "EXPECT_NO_LOG")

#define INTERNAL_UE_EXPECT_LOG(macroName, resultDisposition, Category, Verbosity, Pattern, ExpectedCount, callExpr, ... ) 	do { 		Catch::AssertionHandler catchAssertionHandler( macroName##_catch_sr, CATCH_INTERNAL_LINEINFO, callExpr, resultDisposition ); 		INTERNAL_CATCH_TRY { 			::FExpectedLogScope scope(TEXT(#Category), ::ELogVerbosity::Verbosity, Pattern, ExpectedCount); 			static_cast<void>(__VA_ARGS__); 			if (!scope.HasExpectedCount()) 				catchAssertionHandler.handleMessage( Catch::ResultWas::ExplicitFailure, std::string(TCHAR_TO_UTF8(*scope.Describe())) ); 		} INTERNAL_CATCH_CATCH( catchAssertionHandler ) 		catchAssertionHandler.complete(); 	} while(false) 
namespace UE::LowLevelTests
{

/**
 * Expects log lines until it is destroyed, then fails the current test if their count does not agree, as EXPECT_LOG
 * does. Can be held by a fixture, for lines which its teardown logs.
 */
class FExpectedLog
{
public:
	/**
	 * @param InScope      Scope which counts the lines
	 * @param InLineInfo   Where the expectation is declared, for the failure report
	 * @param InMacroName  Name the failure is reported with
	 */
	FExpectedLog(FExpectedLogScope&& InScope, const Catch::SourceLineInfo& InLineInfo, const char* InMacroName = "EXPECT_LOG")
		: Scope(MoveTemp(InScope))
		, LineInfo(InLineInfo)
		, MacroName(InMacroName)
	{
	}

	FExpectedLog(const FExpectedLog&) = delete;
	FExpectedLog& operator=(const FExpectedLog&) = delete;

	/** May throw, like a failed check does when the test run aborts on failures */
	~FExpectedLog() noexcept(false)
	{
		Check();
	}

	/** Checks the count now rather than when destroyed. Matching lines are still kept out of the output until then. */
	void Check()
	{
		if (bChecked)
		{
			return;
		}
		bChecked = true;

		// Not checked while an exception unwinds the test: the test already fails, and the count is incomplete
		if (std::uncaught_exceptions() > 0 || Scope.HasExpectedCount())
		{
			return;
		}

		Catch::AssertionHandler catchAssertionHandler(Catch::StringRef(MacroName), LineInfo, Catch::StringRef(), Catch::ResultDisposition::ContinueOnFailure);
		catchAssertionHandler.handleMessage(Catch::ResultWas::ExplicitFailure, std::string(TCHAR_TO_UTF8(*Scope.Describe())));
		catchAssertionHandler.complete();
	}

	/** Number of matching lines logged so far */
	int32 GetCount() const
	{
		return Scope.GetCount();
	}

private:
	FExpectedLogScope Scope;
	Catch::SourceLineInfo LineInfo;
	const char* MacroName;
	bool bChecked = false;
};

} // namespace UE::LowLevelTests
