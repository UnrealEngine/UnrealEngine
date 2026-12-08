// Copyright Epic Games, Inc. All Rights Reserved.

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"

#include "Insights/Tests/FunctionalTests/MemoryInsightsTestHelpers.h"

#if WITH_AUTOMATION_TESTS

namespace UE::Insights::Automation::MemoryEditorTraceTests
{

using namespace UE::Insights::Automation::MemoryTests;

const TCHAR* const TestPrefix = TEXT("UnrealInsights.Trace.Analysis.MemoryInsights.EditorTrace.");
constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

////////////////////////////////////////////////////////////////////////////////////////////////////

FString GetSourceTracePath()
{
	return FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("EngineTest/SourceAssets/Utrace/Test.utrace"));
}

FString GetCopyFolder(const TCHAR* Name)
{
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("MemoryInsightsEditorTrace"), Name));
}

/** Frees this fixture records for addresses it never allocated. */
constexpr int32 FixtureInvalidFrees = 22;

/** Several times the slowest query here and well inside the Viewer test run's limit, so a stuck query fails only its own test. */
constexpr double FixtureQueryTimeoutSeconds = 180.0;

/** Known messages from analysing this fixture. The memory errors are counted exactly, so a change in allocation analysis fails. */
void ExpectFixtureAnalysisErrors(FAutomationTestBase& Test, int32 FixtureOpens = 1)
{
	// Closing reopens the trace that was open before the test, one more open when that trace is this fixture.
	TSharedPtr<const TraceServices::IAnalysisSession> Session = GetSession();
	if (Session.IsValid() && FPaths::GetCleanFilename(Session->GetName()) == FPaths::GetCleanFilename(GetSourceTracePath()))
	{
		++FixtureOpens;
	}
	Test.AddExpectedErrorPlain(TEXT("[MemAlloc] Invalid FREE event"), EAutomationExpectedErrorFlags::Contains, FixtureInvalidFrees * FixtureOpens);
	Test.AddExpectedErrorPlain(*FString::Printf(TEXT("[MemAlloc] FREE event errors: %d"), FixtureInvalidFrees),
		EAutomationExpectedErrorFlags::Contains, FixtureOpens);
	Test.AddExpectedErrorPlain(TEXT("frames, but it will be limited to 255 frames!"), EAutomationExpectedErrorFlags::Contains, -1);
	Test.AddExpectedErrorPlain(TEXT("Name=\"<SlowTask>\""), EAutomationExpectedErrorFlags::Contains, -1);
	Test.AddExpectedErrorPlain(TEXT("[Regions] 2 warnings"), EAutomationExpectedErrorFlags::Contains, -1);
	Test.AddExpectedErrorPlain(TEXT("[Logs] Number of inserts (out of order messages)"), EAutomationExpectedErrorFlags::Contains, -1);
	Test.AddExpectedErrorPlain(TEXT("[LogView] Duplicated Log Categories"), EAutomationExpectedErrorFlags::Contains, -1);
	// Each trace these tests open looks this console variable up again.
	Test.AddExpectedErrorPlain(TEXT("failed FindConsoleObject() for 'Insights.EnableUEFNMode'"), EAutomationExpectedErrorFlags::Contains, -1);
}

void AddOpenFixtureSteps(FAutomationTestBase& Test, TArray<FStep>& Steps, const TSharedRef<FFixture>& Fixture, const TCHAR* Name,
	ECacheCopy CacheCopy, TFunction<void()> BeforeOpen = TFunction<void()>())
{
	AddOpenCopySteps(Test, Steps, Fixture, GetSourceTracePath(), GetCopyFolder(Name), CacheCopy, MoveTemp(BeforeOpen));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMemoryEditorTraceAllocsTableTest, FString(TestPrefix) + TEXT("AllocsTable"), TestFlags)
bool FMemoryEditorTraceAllocsTableTest::RunTest(const FString& Parameters)
{
	ExpectFixtureAnalysisErrors(*this);
	TSharedRef<FFixture> Fixture = MakeShared<FFixture>();
	TSharedRef<FAllocsTable> Table = MakeShared<FAllocsTable>();
	Table->QueryStepTimeoutSeconds = FixtureQueryTimeoutSeconds;
	TArray<FStep> Steps;
	AddOpenFixtureSteps(*this, Steps, Fixture, TEXT("AllocsTable"), ECacheCopy::Original);
	AddOpenAllocsTableStep(*this, Steps, Table);

	Steps.Add({ TEXT("symbols from the copy's symbol cache"), 1.0, [this]()
		{
			const TraceServices::IModuleProvider::FStats Stats = GetSymbolStats();
			AddInfo(FString::Printf(TEXT("Symbols: %u discovered (%u cached + %u resolved + %u failed)"), Stats.SymbolsDiscovered,
				Stats.SymbolsCached, Stats.SymbolsResolved, Stats.SymbolsFailed));
			TestTrue(TEXT("Symbols are discovered"), Stats.SymbolsDiscovered > 0);
			TestTrue(TEXT("Symbols come from the symbol cache recorded with the trace"), Stats.SymbolsCached > 0);
			return true;
		} });

	TArray<FRuleQuery> Queries;
	for (ERule Rule : { ERule::aAf, ERule::afA, ERule::Aaf, ERule::aAfB, ERule::AaBf, ERule::aAfaBf, ERule::AfB, ERule::AaB, ERule::AafB, ERule::aABf,
		ERule::AaBCf, ERule::AaBfC, ERule::aABfC, ERule::AaBCfD, ERule::AoB, ERule::AiB })
	{
		Queries.Add({ Rule, { 20.0, 50.0, 80.0, 110.0 } });
	}
	AddQuerySteps(*this, Steps, Table, Queries);
	AddPresetSteps(*this, Steps, Table);
	AddFilterSteps(*this, Steps, Table);

	AddCloseCopySteps(Steps, Fixture, EAfterClose::ReopenCopyOfPrevious);
	RunSteps(*this, MoveTemp(Steps));
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMemoryEditorTraceLlmTagsTest, FString(TestPrefix) + TEXT("LlmTagsVsAllocsTable"), TestFlags)
bool FMemoryEditorTraceLlmTagsTest::RunTest(const FString& Parameters)
{
	ExpectFixtureAnalysisErrors(*this);
	TSharedRef<FFixture> Fixture = MakeShared<FFixture>();
	TSharedRef<FAllocsTable> Table = MakeShared<FAllocsTable>();
	Table->QueryStepTimeoutSeconds = FixtureQueryTimeoutSeconds;
	TArray<FStep> Steps;
	AddOpenFixtureSteps(*this, Steps, Fixture, TEXT("LlmTags"), ECacheCopy::Original);
	AddOpenAllocsTableStep(*this, Steps, Table);

	FLlmChecks Checks;
	Checks.TimeNear = 60.0;
	Checks.MatchingTags = { TEXT("Animation"), TEXT("Lumen"), TEXT("Nanite"), TEXT("Physics"), TEXT("RenderTargets"), TEXT("SceneRender"),
		TEXT("Textures"), TEXT("UObject"), TEXT("Particles"), TEXT("Shaders") };
	// This trace tags some Audio and Meshes allocations outside those groups.
	Checks.DiagnosticTags = { TEXT("Audio"), TEXT("Meshes") };
	Checks.TableTags = { TEXT("ProgramSize") };
	AddLlmTagSteps(*this, Steps, Table, Checks);

	AddCloseCopySteps(Steps, Fixture, EAfterClose::ReopenCopyOfPrevious);
	RunSteps(*this, MoveTemp(Steps));
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMemoryEditorTraceSymbolCacheReopenTest, FString(TestPrefix) + TEXT("SymbolCacheReopen"), TestFlags)
bool FMemoryEditorTraceSymbolCacheReopenTest::RunTest(const FString& Parameters)
{
	ExpectFixtureAnalysisErrors(*this, 2);
	TSharedRef<FFixture> Fixture = MakeShared<FFixture>();
	TSharedRef<FLogCapture> Log = MakeShared<FLogCapture>();
	TSharedRef<int64> CacheSize = MakeShared<int64>(0);
	TSharedRef<FString> InterimTrace = MakeShared<FString>();
	TArray<FStep> Steps;
	Steps.Add({ TEXT("capture the log"), 1.0, [Log]() { GLog->AddOutputDevice(&Log.Get()); return true; } });
	AddOpenFixtureSteps(*this, Steps, Fixture, TEXT("SymbolCacheReopen"), ECacheCopy::Original);

	Steps.Add({ TEXT("close the copy"), 1.0, [this, Fixture, Log, CacheSize, InterimTrace]()
		{
			const TArray<int64> Loaded = FindLoggedCounts(*Log, TEXT("[Modules] Loaded "), TEXT(" symbols from cache."));
			AddInfo(FString::Printf(TEXT("First open: loaded %s symbols from cache"), Loaded.Num() > 0 ? *LexToString(Loaded.Last()) : TEXT("no")));
			TestTrue(TEXT("Without the editor's binaries, the first open loads symbols from the cache"), Loaded.Num() == 1 && Loaded.Last() > 0);
			*CacheSize = IFileManager::Get().FileSize(*Fixture->CachePath);
			Fixture->ClosingSession = GetSession();
			Log->Reset();
			*InterimTrace = Fixture->Folder + TEXT("_Interim") / FPaths::GetCleanFilename(GetViewerModeTracePath());
			IFileManager::Get().DeleteDirectory(*FPaths::GetPath(*InterimTrace), false, true);
			TestEqual(TEXT("A small trace is copied to switch to"), (int32)IFileManager::Get().Copy(**InterimTrace, *GetViewerModeTracePath()),
				(int32)COPY_OK);
			StartAnalysis(*InterimTrace);
			return true;
		} });
	Steps.Add({ TEXT("the copy's session to be released"), OpenTimeoutSeconds, [Fixture, InterimTrace]()
		{
			return !Fixture->ClosingSession.IsValid() && IsAnalyzed(*InterimTrace);
		} });
	Steps.Add({ TEXT("the symbol cache after closing, and reopen the copy"), 1.0, [this, Fixture, Log, CacheSize]()
		{
			const TArray<int64> Added = FindLoggedCounts(*Log, TEXT("[Modules] Added "), TEXT(" symbols to the "));
			AddInfo(FString::Printf(TEXT("On close: added %s symbols"), Added.Num() > 0 ? *LexToString(Added.Last()) : TEXT("no")));
			const int64 SizeAfterClose = IFileManager::Get().FileSize(*Fixture->CachePath);
			AddInfo(FString::Printf(TEXT("Symbol cache: %lld bytes before closing, %lld after"), *CacheSize, SizeAfterClose));
			TestTrue(TEXT("The symbol cache is kept next to the trace, with the trace's name"), SizeAfterClose >= *CacheSize && SizeAfterClose > 0);
			Log->Reset();
			StartAnalysis(Fixture->TracePath);
			return true;
		} });
	Steps.Add({ TEXT("analysis and symbol resolution of the reopened copy"), OpenTimeoutSeconds,
		[Fixture]() { return IsMemoryInsightsReady(Fixture->TracePath); } });
	Steps.Add({ TEXT("symbols loaded from the cache on reopening"), 1.0, [this, Log]()
		{
			const TArray<int64> Loaded = FindLoggedCounts(*Log, TEXT("[Modules] Loaded "), TEXT(" symbols from cache."));
			AddInfo(FString::Printf(TEXT("Reopen: loaded %s symbols from cache"), Loaded.Num() > 0 ? *LexToString(Loaded.Last()) : TEXT("no")));
			TestTrue(TEXT("Reopening the trace reads the same symbol cache: the log reports symbols loaded from cache"),
				Loaded.Num() == 1 && Loaded.Last() > 0);
			return true;
		} });

	AddCloseCopySteps(Steps, Fixture, EAfterClose::ReopenCopyOfPrevious);
	Steps.Add({ TEXT("delete the small trace's copy"), 1.0, [InterimTrace]()
		{
			if (!InterimTrace->IsEmpty())
			{
				IFileManager::Get().DeleteDirectory(*FPaths::GetPath(*InterimTrace), false, true);
			}
			return true;
		}, true });
	Steps.Add({ TEXT("stop capturing the log"), 1.0, [Log]() { GLog->RemoveOutputDevice(&Log.Get()); return true; }, true });
	RunSteps(*this, MoveTemp(Steps));
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMemoryEditorTraceCorruptedSymbolCacheTest, FString(TestPrefix) + TEXT("CorruptedSymbolCache"), TestFlags)
bool FMemoryEditorTraceCorruptedSymbolCacheTest::RunTest(const FString& Parameters)
{
	ExpectFixtureAnalysisErrors(*this);
	AddExpectedErrorPlain(TEXT("Failed to open cache file table of contents."), EAutomationExpectedErrorFlags::Contains, 0);
	TSharedRef<FFixture> Fixture = MakeShared<FFixture>();
	TSharedRef<FLogCapture> Log = MakeShared<FLogCapture>();
	TArray<FStep> Steps;
	Steps.Add({ TEXT("capture the log"), 1.0, [Log]() { GLog->AddOutputDevice(&Log.Get()); return true; } });
	AddOpenFixtureSteps(*this, Steps, Fixture, TEXT("CorruptedSymbolCache"), ECacheCopy::Corrupted, [Log]() { Log->Reset(); });

	Steps.Add({ TEXT("the corrupted symbol cache in the log"), 1.0, [this, Log]()
		{
			const bool bReported = Log->GetLines().ContainsByPredicate([](const FString& Line)
				{
					return Line.StartsWith(TEXT("LogAnalysisCache:")) && Line.Contains(TEXT("Failed to open cache file table of contents."));
				});
			TestTrue(TEXT("Opening the trace with a corrupted symbol cache reports that its table of contents can't be read"), bReported);
			TestTrue(TEXT("Analysis of the trace still completes"), GetSession().IsValid() && GetSession()->IsAnalysisComplete());
			return true;
		} });

	AddCloseCopySteps(Steps, Fixture, EAfterClose::ReopenCopyOfPrevious);
	Steps.Add({ TEXT("stop capturing the log"), 1.0, [Log]() { GLog->RemoveOutputDevice(&Log.Get()); return true; }, true });
	RunSteps(*this, MoveTemp(Steps));
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMemoryEditorTraceModulesViewSortingTest, FString(TestPrefix) + TEXT("ModulesViewSorting"), TestFlags)
bool FMemoryEditorTraceModulesViewSortingTest::RunTest(const FString& Parameters)
{
	ExpectFixtureAnalysisErrors(*this);
	TSharedRef<FFixture> Fixture = MakeShared<FFixture>();
	TArray<FStep> Steps;
	AddOpenFixtureSteps(*this, Steps, Fixture, TEXT("ModulesView"), ECacheCopy::Original);
	AddModulesSortingSteps(*this, Steps);
	AddCloseCopySteps(Steps, Fixture, EAfterClose::ReopenCopyOfPrevious);
	RunSteps(*this, MoveTemp(Steps));
	return true;
}

} // namespace UE::Insights::Automation::MemoryEditorTraceTests

#endif // WITH_AUTOMATION_TESTS
