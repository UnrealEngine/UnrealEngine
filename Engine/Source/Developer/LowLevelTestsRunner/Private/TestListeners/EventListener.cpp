// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Logging/LogMacros.h"
#include "Misc/DateTime.h"
#include "Misc/Timespan.h"
#include "TestRunnerPrivate.h"

#include <catch2/catch_test_case_info.hpp>
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>
#include <catch2/reporters/catch_reporter_streaming_base.hpp>

#include <thread>
#include <chrono>
#include <string>

#if UE_WITH_CODE_COVERAGE_METHOD_ONLY
#include "PerTestCoverageLayout.h"
#include "Containers/Set.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Modules/ModuleManager.h"
#include "TestCommon/Initialization.h"
#endif

namespace UE::LowLevelTests
{

DEFINE_LOG_CATEGORY_STATIC(LogLowLevelTests, Log, VeryVerbose);

class FEventListener final : public Catch::EventListenerBase
{
private:
	FDateTime TestStarted;
	std::thread* TimeoutThread = nullptr;
	std::string CurrentTest;

#if UE_WITH_CODE_COVERAGE_METHOD_ONLY
	// Per-test function-level coverage attribution (-CodeCoverage -CodeCoverageMethodOnly). See
	// PerTestCoverageLayout.h for how NameRefs join back to source functions offline. Method-only only:
	// full-coverage lcov function names are demangled and can't hash-join back to a NameRef.
	FCoverageCounterLayout CoverageLayout;
	TArray<uint64> PrevCounterSnapshot;
	TArray<uint64> AccumulatedDeltaSum; // sum of every test's delta, per global counter index - see check below

	// Counters at testRunStarting, before any test case has run - boot-time coverage (static init, module
	// loading, lazy singletons) already happened by then and must not be diffed into the first test case.
	TArray<uint64> InitialCounterSnapshot;

	// Current test's own defining file (Catch2's TestCaseInfo.lineInfo.file), so its coverage attributes to
	// its own module rather than whichever module's build happened to compile it in (see FTestCoverageEntry::TestFile).
	FString CurrentTestFile;

	// Set when a module finishes loading during the current test's delta window (see FTestCoverageEntry::bImpure);
	// cleared at the start of each window.
	bool bModuleLoadedInCurrentWindow = false;
	FDelegateHandle OnModulesChangedHandle;

	// One entry per test case that touched at least one counter, in run order. FunctionIndices index into
	// CoverageLayout.NameRefs (deduped).
	struct FTestCoverageEntry
	{
		FString TestName;
		FString TestFile;
		TArray<uint32> FunctionIndices;

		// True if another module finished loading (StartupModule() + lazy UObject registration) during this
		// test's window - FunctionIndices may then include that module's one-time init, not just this test's
		// own coverage. Module-level (lcov) attribution is unaffected.
		bool bImpure = false;
	};
	TArray<FTestCoverageEntry> TestCoverageEntries;

	void CoverageTestRunStarting()
	{
		CoverageLayout = DiscoverCoverageCounterLayout();
		if (!CoverageLayout.bValid)
		{
			return;
		}
		uint64* CountersBegin = GetProfileCountersBegin();
		size_t NumCounters = GetProfileCountersEnd() - CountersBegin;

		// Seed from live counters, not zero, so the first test case doesn't absorb boot-time coverage.
		InitialCounterSnapshot.SetNumUninitialized(NumCounters);
		for (size_t i = 0; i < NumCounters; ++i)
		{
			InitialCounterSnapshot[i] = CountersBegin[i];
		}
		PrevCounterSnapshot = InitialCounterSnapshot;
		AccumulatedDeltaSum.SetNumZeroed(NumCounters);

		OnModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddLambda(
			[this](FName ModuleName, EModuleChangeReason ChangeReason)
			{
				if (ChangeReason == EModuleChangeReason::ModuleLoaded)
				{
					bModuleLoadedInCurrentWindow = true;
				}
			});
	}

	// A module that finishes loading mid-run (modular/Explicit test targets only - see bModuleLoadedInCurrentWindow)
	// can extend the process's live counters range after CoverageTestRunStarting already sized the snapshot
	// arrays and decoded CoverageLayout for the smaller, original range. Left unhandled, later indices in
	// [OldNumCounters, NumCounters) index past those fixed-size TArrays - silent OOB, not a crash.
	void GrowCoverageTrackingIfNeeded(uint64* CountersBegin, size_t NumCounters)
	{
		int32 OldNumCounters = PrevCounterSnapshot.Num();
		if (NumCounters <= static_cast<size_t>(OldNumCounters))
		{
			return;
		}

		PrevCounterSnapshot.SetNumUninitialized(static_cast<int32>(NumCounters));
		InitialCounterSnapshot.SetNumUninitialized(static_cast<int32>(NumCounters));
		AccumulatedDeltaSum.SetNumZeroed(static_cast<int32>(NumCounters));
		for (size_t i = static_cast<size_t>(OldNumCounters); i < NumCounters; ++i)
		{
			// Seed the newly-appeared range from its current value, same as the boot-time seed in
			// CoverageTestRunStarting - whatever ran to bring a just-loaded module's counters to this point
			// belongs to its module init, not to whichever test happens to be running right now.
			PrevCounterSnapshot[i] = CountersBegin[i];
			InitialCounterSnapshot[i] = CountersBegin[i];
		}

		// Re-decode over the full, now-larger counters/data range - earlier records don't move, so existing
		// indices resolve to the same functions; the new range's records resolve for the first time.
		CoverageLayout = DiscoverCoverageCounterLayout();
	}

	// Diffs counters since the last snapshot; if CurrentTestName is set (a real test ending, not the
	// end-of-run sweep - see CoverageTestRunEnded), records which functions changed as that test's coverage.
	// Reports the counters snapshot it read via OutCountersBegin/OutNumCounters so CoverageTestRunEnded's
	// verification pass can reuse the exact same read instead of taking its own, later one - two independent
	// reads would leave a window for something else to change a counter in between.
	void CoverageTestCaseEnded(const FString* CurrentTestName, uint64** OutCountersBegin = nullptr, size_t* OutNumCounters = nullptr)
	{
		if (!CoverageLayout.bValid)
		{
			return;
		}
		uint64* CountersBegin = GetProfileCountersBegin();
		size_t NumCounters = GetProfileCountersEnd() - CountersBegin;
		if (OutCountersBegin) { *OutCountersBegin = CountersBegin; }
		if (OutNumCounters) { *OutNumCounters = NumCounters; }

		GrowCoverageTrackingIfNeeded(CountersBegin, NumCounters);
		if (!CoverageLayout.bValid)
		{
			return;
		}

		TSet<uint32> TouchedFunctions;
		for (size_t i = 0; i < NumCounters; ++i)
		{
			uint64 Delta = CountersBegin[i] - PrevCounterSnapshot[i]; // counters only increase - safe unsigned diff
			if (Delta != 0)
			{
				AccumulatedDeltaSum[i] += Delta;
				PrevCounterSnapshot[i] = CountersBegin[i];
				if (CurrentTestName != nullptr)
				{
					TouchedFunctions.Add(CoverageLayout.CounterIndexToFunctionIndex[static_cast<int32>(i)]);
				}
			}
		}

		if (CurrentTestName != nullptr && TouchedFunctions.Num() > 0)
		{
			FTestCoverageEntry& Entry = TestCoverageEntries.AddDefaulted_GetRef();
			Entry.TestName = *CurrentTestName;
			Entry.TestFile = CurrentTestFile;
			Entry.FunctionIndices = TouchedFunctions.Array();
			Entry.bImpure = bModuleLoadedInCurrentWindow;
		}

		// Next window starts clean - a module load belongs only to the window it happened in.
		bModuleLoadedInCurrentWindow = false;
	}

	// Verifies the per-test deltas reconstruct the final counter state, as a trustworthiness guard for this
	// build. Writes the sidecar (see WriteCoverageSidecar) regardless - a mismatch still writes best-effort data.
	void CoverageTestRunEnded()
	{
		if (!CoverageLayout.bValid)
		{
			return;
		}
		// Sweeps up activity after the last testCaseEnded (teardown, background threads) into its own
		// untitled bucket rather than misattributing it to the last real test.
		uint64* CountersBegin = nullptr;
		size_t NumCounters = 0;
		CoverageTestCaseEnded(nullptr, &CountersBegin, &NumCounters);

		FModuleManager::Get().OnModulesChanged().Remove(OnModulesChangedHandle);

		// Verification below reuses the exact snapshot the sweep just read above - taking a second,
		// independent read here would reopen the race this fix removes (see CoverageTestCaseEnded comment).
		size_t MismatchCount = 0;
		for (size_t i = 0; i < NumCounters; ++i)
		{
			// Final value should be the boot-time baseline plus every test's own delta.
			if (AccumulatedDeltaSum[i] != CountersBegin[i] - InitialCounterSnapshot[i])
			{
				++MismatchCount;
			}
		}
		UE_CLOGF(MismatchCount == 0, LogLowLevelTests, Log,
			"Per-test coverage: reconstruction check PASSED (%" SIZE_T_FMT " counters, %d functions).",
			NumCounters, CoverageLayout.NameRefs.Num());
		UE_CLOGF(MismatchCount != 0, LogLowLevelTests, Warning,
			"Per-test coverage: reconstruction check FAILED (%" SIZE_T_FMT "/%" SIZE_T_FMT " counters mismatched) - per-test attribution may be incomplete for this build.",
			MismatchCount, NumCounters);

		WriteCoverageSidecar();
	}

	// Writes <UE_PER_TEST_COVERAGE_SIDECAR> as JSON Lines (a partial file from a crash is still parseable):
	// {"functions":["<NameRef>",...]} once, then {"test":..,"file":..,"functions":[<index>,...],"impure":true}
	// per entry (impure omitted when false). NameRefs are decimal strings, not JSON numbers, to avoid losing
	// precision above 2^53 when a consumer joins against a recomputed MD5 hash (see PerTestCoverageLayout.h).
	void WriteCoverageSidecar()
	{
		FString SidecarPath = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_PER_TEST_COVERAGE_SIDECAR"));
		if (SidecarPath.IsEmpty())
		{
			return;
		}

		// Targets with bUsePlatformFileStub=true route file I/O through a stub that always fails (see
		// PlatformFileModuleStub.cpp). Borrow the real platform file for this one write, then restore the
		// stub.
		IPlatformFile& PreviousPlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		UseDefaultPlatformFile();

		TStringBuilder<4096> Json;
		Json << TEXT("{\"functions\":[");
		for (int32 i = 0; i < CoverageLayout.NameRefs.Num(); ++i)
		{
			if (i > 0)
			{
				Json << TEXT(",");
			}
			Json << TEXT("\"") << CoverageLayout.NameRefs[i] << TEXT("\"");
		}
		Json << TEXT("]}") << LINE_TERMINATOR;

		// Test names and file paths can both contain quotes/backslashes (paths always do, on Windows).
		auto AppendJsonEscaped = [&Json](const FString& Value)
		{
			for (TCHAR Ch : Value)
			{
				if (Ch == TEXT('"') || Ch == TEXT('\\'))
				{
					Json << TEXT('\\');
				}
				Json << Ch;
			}
		};

		for (const FTestCoverageEntry& Entry : TestCoverageEntries)
		{
			Json << TEXT("{\"test\":\"");
			AppendJsonEscaped(Entry.TestName);
			Json << TEXT("\",\"file\":\"");
			AppendJsonEscaped(Entry.TestFile);
			Json << TEXT("\",\"functions\":[");
			for (int32 i = 0; i < Entry.FunctionIndices.Num(); ++i)
			{
				if (i > 0)
				{
					Json << TEXT(",");
				}
				Json << Entry.FunctionIndices[i];
			}
			Json << TEXT("]");
			if (Entry.bImpure)
			{
				Json << TEXT(",\"impure\":true");
			}
			Json << TEXT("}") << LINE_TERMINATOR;
		}

		if (FFileHelper::SaveStringToFile(Json.ToView(), *SidecarPath))
		{
			UE_LOGF(LogLowLevelTests, Log, "Per-test coverage: wrote sidecar for %d test(s) to %ls.", TestCoverageEntries.Num(), *SidecarPath);
		}
		else
		{
			UE_LOGF(LogLowLevelTests, Warning, "Per-test coverage: could not write sidecar to %ls.", *SidecarPath);
		}

		FPlatformFileManager::Get().SetPlatformFile(PreviousPlatformFile);
	}
#endif

	void logMessageOnTimeout()
	{
		std::string CurrentTestLocal;
		if (ITestRunner* TestRunner = ITestRunner::Get())
		{
			while (true)
			{
				if (CurrentTestLocal != CurrentTest)
				{
					CurrentTestLocal = CurrentTest;
					std::this_thread::sleep_for(std::chrono::minutes(TestRunner->GetTimeoutMinutes()));
					UE_CLOGF(CurrentTestLocal == CurrentTest, LogLowLevelTests, Error,
						"Timeout detected: Test case \"%s\" has been running for more than %d minute(s)", CurrentTest.c_str(), TestRunner->GetTimeoutMinutes());
					
				}
				else // test still running after timeout reached, prevent CPU spinning
				{
					std::this_thread::sleep_for(std::chrono::seconds(1));
				}
			}
		}
	}

public:
	using EventListenerBase::EventListenerBase;

#if UE_WITH_CODE_COVERAGE_METHOD_ONLY
	void testRunStarting(const Catch::TestRunInfo& TestRunInfo) final
	{
		CoverageTestRunStarting();
	}

	void testRunEnded(const Catch::TestRunStats& TestRunStats) final
	{
		CoverageTestRunEnded();
	}
#endif

	void sectionStarting(const Catch::SectionInfo& SectionInfo) final
	{
		if (ITestRunner* TestRunner = ITestRunner::Get())
		{
			if (SectionInfo.name != CurrentTest)
			{
				UE_CLOGF(TestRunner->IsDebugMode(), LogLowLevelTests, Display,
					"running section \"%s\" (line %" SIZE_T_FMT ")",
					SectionInfo.name.c_str(),
					SIZE_T(SectionInfo.lineInfo.line));
			}
		}
	}

	void testCaseStarting(const Catch::TestCaseInfo& TestInfo) final
	{
#if UE_WITH_CODE_COVERAGE_METHOD_ONLY
		// Not gated on ITestRunner below - coverage attribution shouldn't depend on it being available.
		CurrentTestFile = TestInfo.lineInfo.file;
#endif
		// Also feeds coverage attribution (ungated), so must not depend on ITestRunner either.
		CurrentTest = TestInfo.name;

		if (ITestRunner* TestRunner = ITestRunner::Get())
		{
			if (TimeoutThread == nullptr && TestRunner->GetTimeoutMinutes() > 0)
			{
				TimeoutThread = new std::thread(&FEventListener::logMessageOnTimeout, this);
			}

			TestStarted = FDateTime::Now();
			UE_CLOGF(TestRunner->IsDebugMode(), LogLowLevelTests, Display,
				"Started test case \"%s\" at %s(%" SIZE_T_FMT ") with tags %s",
				TestInfo.name.c_str(),
				TestInfo.lineInfo.file,
				SIZE_T(TestInfo.lineInfo.line),
				TestInfo.tagsAsString().c_str());
		}
	}

	void testCaseEnded(const Catch::TestCaseStats& TestCaseStats) final
	{
#if UE_WITH_CODE_COVERAGE_METHOD_ONLY
		FString CurrentTestName(CurrentTest.c_str());
		CoverageTestCaseEnded(&CurrentTestName);
#endif
		if (ITestRunner* TestRunner = ITestRunner::Get())
		{
			FTimespan Duration = FDateTime::Now() - TestStarted;
			
			TStringBuilder<64> DurationText;
			const int32 Hours = Duration.GetHours();
			const int32 Minutes = Duration.GetMinutes();
			const double Seconds = Duration.GetSeconds();
			if (Hours > 0)
			{
				DurationText << Hours << TEXTVIEW("h ");
			}
			if (Hours > 0 || Minutes > 0)
			{
				DurationText << Minutes << TEXTVIEW("m ");
			}
			if (Hours > 0 || Minutes > 0 || Seconds >= 1.0)
			{
				DurationText.Appendf(TEXT("%.3fs "), Seconds);
			}
			else
			{
				DurationText << Duration.GetFractionMilli() << TEXTVIEW("ms");
			}

			UE_CLOGF(TestRunner->IsDebugMode(), LogLowLevelTests, Display,
				"Test took %ls",
				*DurationText);

			UE_CLOGF(TestRunner->IsDebugMode() && TestCaseStats.totals.testCases.failed > 0,
				LogLowLevelTests, Error, "Failed test case \"%s\" at %s(%" SIZE_T_FMT ")",
				TestCaseStats.testInfo->name.c_str(),
				TestCaseStats.testInfo->lineInfo.file,
				SIZE_T(TestCaseStats.testInfo->lineInfo.line));
		}
	}

	void assertionEnded(const Catch::AssertionStats& AssertionStats) final
	{
		if (ITestRunner* TestRunner = ITestRunner::Get())
		{
			const bool bShouldLogAssertion = TestRunner->HasLogOutput() && !AssertionStats.assertionResult.succeeded();
			if (bShouldLogAssertion)
			{
				if (AssertionStats.assertionResult.hasExpandedExpression())
				{
					UE_LOGF( LogLowLevelTests, Error, "Assertion \"%s\" failed with \"%s\" at %s(%" SIZE_T_FMT ")",
							AssertionStats.assertionResult.getExpression().c_str(),
							AssertionStats.assertionResult.getExpandedExpression().c_str(),
							AssertionStats.assertionResult.getSourceInfo().file,
							SIZE_T(AssertionStats.assertionResult.getSourceInfo().line));
				}
				else
				{
					UE_LOGF( LogLowLevelTests, Error, "Assertion \"%s\" failed at %s(%" SIZE_T_FMT ")",
							AssertionStats.assertionResult.getExpression().c_str(),
							AssertionStats.assertionResult.getSourceInfo().file,
							SIZE_T(AssertionStats.assertionResult.getSourceInfo().line));
				}

				for (const Catch::MessageInfo& Info : AssertionStats.infoMessages)
				{
					UE_LOGF( LogLowLevelTests, Warning, "Info: \"%s\" at %s(%" SIZE_T_FMT ")",
							Info.message.c_str(),
							Info.lineInfo.file,
							SIZE_T(Info.lineInfo.line));
				}
			}
		}
	}
};

CATCH_REGISTER_LISTENER(FEventListener);

} // UE::LowLevelTests
