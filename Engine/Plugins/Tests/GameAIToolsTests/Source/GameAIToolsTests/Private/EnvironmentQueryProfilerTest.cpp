// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Engine/World.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryInstanceBlueprintWrapper.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "EnvironmentQuery/EnvQueryOption.h"
#include "EnvironmentQuery/Generators/EnvQueryGenerator_SimpleGrid.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_Distance.h"
#include "GameAIToolsTestHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Scripting/EnvironmentQueryDebugSubsystem.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if USE_EQS_DEBUGGER

namespace UE::GameAIToolsTests::EnvironmentQueryProfiler
{
	UEnvQuery* MakeQuery()
	{
		UEnvQuery* Query = NewObject<UEnvQuery>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UEnvQuery::StaticClass(), TEXT("EQSProfilerTest")), RF_Transient);
		UEnvQueryOption* Option = NewObject<UEnvQueryOption>(Query);
		UEnvQueryGenerator_SimpleGrid* Grid = NewObject<UEnvQueryGenerator_SimpleGrid>(Option);
		Grid->ProjectionData.TraceMode = EEnvQueryTrace::None;
		Option->Generator = Grid;
		UEnvQueryTest_Distance* Distance = NewObject<UEnvQueryTest_Distance>(Option);
		Distance->TestPurpose = EEnvTestPurpose::Score;
		Option->Tests.Add(Distance);
		Query->GetOptionsMutable().Add(Option);
		return Query;
	}

	/** Runs Query through the EQS manager, as an AI does, and ticks the manager until the query finished; false when it did not. */
	bool RunToCompletion(UWorld& World, UEnvQueryManager& Manager, UEnvQuery& Query, AActor& Querier)
	{
		TStrongObjectPtr<UEnvQueryInstanceBlueprintWrapper> Wrapper(UEnvQueryManager::RunEQSQuery(&World, &Query, &Querier, EEnvQueryRunMode::AllMatching, UEnvQueryInstanceBlueprintWrapper::StaticClass()));
		for (int32 Tick = 0; Tick < 100 && Wrapper && !Wrapper->IsQueryFinished(); ++Tick)
		{
			Manager.Tick(0.1f);
		}
		return Wrapper && Wrapper->GetQueryStatus() == EEnvQueryStatus::Success;
	}

	/** The Profiler row recorded for this test's query; the manager renames its copy of the query, so the row name only starts with the test's prefix. */
	const FEnvQueryProfilerEntry* FindRow(const TArray<FEnvQueryProfilerEntry>& Rows)
	{
		return Rows.FindByPredicate([](const FEnvQueryProfilerEntry& Row) { return Row.QueryName.ToString().StartsWith(TEXT("EQSProfilerTest")); });
	}

	void WriteFile(const FString& Path, const TArray<uint8>& Bytes)
	{
		FFileHelper::SaveArrayToFile(Bytes, *Path);
	}

	TArray<uint8> Int32Bytes(int32 Value)
	{
		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(sizeof(Value));
		FMemory::Memcpy(Bytes.GetData(), &Value, sizeof(Value));
		return Bytes;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnvironmentQueryProfilerTest, "AI.EQS.EditorTools.Profiler",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FEnvironmentQueryProfilerTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameAIToolsTests;
	using namespace UE::GameAIToolsTests::EnvironmentQueryProfiler;

	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	UEnvQueryManager* Manager = World ? UEnvQueryManager::GetCurrent(World) : nullptr;
	if (World == nullptr || Manager == nullptr)
	{
		AddError(TEXT("The editor world and its EQS manager exist"));
		return false;
	}

	// the stats are process-wide: work on an empty set and put the user's back (a save and load would drop LastTickTime and LastTickFrame)
	const TMap<FName, FEQSDebugger::FStatsInfo> UserStats = UEnvQueryManager::DebuggerStats;
	UEnvQueryManager::DebuggerStats.Empty();
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("EQSProfilerTest")));
	IFileManager::Get().MakeDirectory(*Directory, /*Tree*/true);
	ON_SCOPE_EXIT
	{
		UEnvQueryManager::DebuggerStats = UserStats;
		IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists*/false, /*Tree*/true);
	};
	TestEqual(TEXT("No row while nothing is recorded"), UEnvironmentQueryDebugSubsystem::GetProfilerStats().Num(), 0);

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	AActor* Querier = World->SpawnActor<AActor>(SpawnParameters);
	if (Querier == nullptr)
	{
		AddError(TEXT("A querier actor spawns in the editor world"));
		return false;
	}
	ON_SCOPE_EXIT
	{
		Querier->Destroy();
	};

	// a query the manager runs in the editor world is recorded
	TStrongObjectPtr<UEnvQuery> Query(MakeQuery());
	if (!TestTrue(TEXT("The query runs to the end"), RunToCompletion(*World, *Manager, *Query, *Querier)))
	{
		return false;
	}
	const TArray<FEnvQueryProfilerEntry> Rows = UEnvironmentQueryDebugSubsystem::GetProfilerStats();
	const FEnvQueryProfilerEntry* Row = FindRow(Rows);
	if (!TestNotNull(TEXT("The run is recorded"), Row))
	{
		return false;
	}
	const FName RowName = Row->QueryName;
	TestEqual(TEXT("One run is counted"), Row->NumRuns, 1);
	TestTrue(TEXT("The worst run is not shorter than the average"), Row->WorstTimeMs >= Row->AverageTimeMs);

	const FEnvQueryProfilerDetails Details = UEnvironmentQueryDebugSubsystem::GetProfilerDetails(RowName);
	TestEqual(TEXT("The details carry the row"), Details.Summary.NumRuns, 1);
	if (TestEqual(TEXT("The details list the query's one option"), Details.Options.Num(), 1))
	{
		const FEnvQueryProfilerOption& Option = Details.Options[0];
		TestEqual(TEXT("It is option 0"), Option.OptionIndex, 0);
		TestEqual(TEXT("picked in every run"), Option.PickRate, 1.f);
		if (TestEqual(TEXT("with a generator and a test step"), Option.Steps.Num(), 2))
		{
			TestTrue(TEXT("The generator comes first"), Option.Steps[0].bIsGenerator && Option.Steps[0].Index == 0);
			TestEqual(TEXT("A plain generator records no name"), Option.Steps[0].GeneratorName, FName(NAME_None));
			TestTrue(TEXT("The test is test 0"), !Option.Steps[1].bIsGenerator && Option.Steps[1].Index == 0);
			TestTrue(TEXT("The generator's worst run produced items"), Option.Steps[0].WorstNumItems > 0);
		}
	}

	// save, change the stats by a second run, load: the saved stats are back
	const FString StatsPath = FPaths::Combine(Directory, TEXT("Stats.ue_eqs"));
	UEnvironmentQueryDebugSubsystem::SaveProfilerStats(StatsPath);
	TestTrue(TEXT("SaveProfilerStats writes the file"), IFileManager::Get().FileExists(*StatsPath));
	RunToCompletion(*World, *Manager, *Query, *Querier);
	const TArray<FEnvQueryProfilerEntry> SecondRows = UEnvironmentQueryDebugSubsystem::GetProfilerStats();
	const FEnvQueryProfilerEntry* SecondRow = FindRow(SecondRows);
	TestTrue(TEXT("A second run is counted"), SecondRow && SecondRow->NumRuns == 2);
	UEnvironmentQueryDebugSubsystem::LoadProfilerStats(StatsPath);
	const TArray<FEnvQueryProfilerEntry> Loaded = UEnvironmentQueryDebugSubsystem::GetProfilerStats();
	TestEqual(TEXT("LoadProfilerStats restores the saved rows"), Loaded.Num(), 1);
	const FEnvQueryProfilerEntry* LoadedRow = FindRow(Loaded);
	TestTrue(TEXT("and the saved run count"), LoadedRow && LoadedRow->NumRuns == 1);

	// a save over an existing file replaces it
	RunToCompletion(*World, *Manager, *Query, *Querier);
	UEnvironmentQueryDebugSubsystem::SaveProfilerStats(StatsPath);
	UEnvQueryManager::DebuggerStats.Empty();
	UEnvironmentQueryDebugSubsystem::LoadProfilerStats(StatsPath);
	const TArray<FEnvQueryProfilerEntry> ReplacedRows = UEnvironmentQueryDebugSubsystem::GetProfilerStats();
	const FEnvQueryProfilerEntry* ReplacedRow = FindRow(ReplacedRows);
	TestTrue(TEXT("A save over an existing file replaces it"), ReplacedRow && ReplacedRow->NumRuns == 2);

	// a file of no stats loads and empties the stats, as Load Stats does
	const FString EmptyPath = FPaths::Combine(Directory, TEXT("Empty.ue_eqs"));
	const TMap<FName, FEQSDebugger::FStatsInfo> Recorded = UEnvQueryManager::DebuggerStats;
	UEnvQueryManager::DebuggerStats.Empty();
	UEnvironmentQueryDebugSubsystem::SaveProfilerStats(EmptyPath);
	TestEqual(TEXT("A file of no stats is its 4-byte record count"), IFileManager::Get().FileSize(*EmptyPath), static_cast<int64>(sizeof(int32)));
	UEnvQueryManager::DebuggerStats = Recorded;
	UEnvironmentQueryDebugSubsystem::LoadProfilerStats(EmptyPath);
	TestEqual(TEXT("Loading it leaves no row"), UEnvironmentQueryDebugSubsystem::GetProfilerStats().Num(), 0);
	UEnvQueryManager::DebuggerStats = Recorded;

	// a record whose tick range lies outside its samples, as a loaded file can hold
	FEQSDebugger::FStatsInfo BadTickRange;
	BadTickRange.TotalAvgCount = 1;
	BadTickRange.FirstTickEntry = 0;
	BadTickRange.LastTickEntry = 5;
	UEnvQueryManager::DebuggerStats.Add(TEXT("BadTickRange"), BadTickRange);
	const TArray<FEnvQueryProfilerEntry> BadTickRows = UEnvironmentQueryDebugSubsystem::GetProfilerStats();
	const FEnvQueryProfilerEntry* BadTickRow = BadTickRows.FindByPredicate([](const FEnvQueryProfilerEntry& Entry) { return Entry.QueryName == TEXT("BadTickRange"); });
	TestTrue(TEXT("A tick range past the samples gives no load"), BadTickRow && BadTickRow->AverageLoad == 0.f);
	const FEnvQueryProfilerDetails BadTickDetails = UEnvironmentQueryDebugSubsystem::GetProfilerDetails(TEXT("BadTickRange"));
	TestEqual(TEXT("and no tick load graph"), BadTickDetails.TickLoad.Num(), 0);
	TestEqual(TEXT("A record without per-step data has no option"), BadTickDetails.Options.Num(), 0);

	// raises
	TestRaises(*this, TEXT("GetProfilerDetails of an unknown name"), TEXT("no stats recorded for NotRecorded"), [] { UEnvironmentQueryDebugSubsystem::GetProfilerDetails(TEXT("NotRecorded")); });
	FEQSDebugger::FStatsInfo NoRun;
	UEnvQueryManager::DebuggerStats.Add(TEXT("NoRun"), NoRun);
	TestRaises(*this, TEXT("GetProfilerDetails of a record with no finished run"), TEXT("no finished run"), [] { UEnvironmentQueryDebugSubsystem::GetProfilerDetails(TEXT("NoRun")); });

	const FString WrongExtension = FPaths::Combine(Directory, TEXT("Stats.txt"));
	TestRaises(*this, TEXT("SaveProfilerStats to an empty path"), TEXT("needs a file path"), [] { UEnvironmentQueryDebugSubsystem::SaveProfilerStats(FString()); });
	TestRaises(*this, TEXT("LoadProfilerStats from an empty path"), TEXT("needs a file path"), [] { UEnvironmentQueryDebugSubsystem::LoadProfilerStats(FString()); });
	TestRaises(*this, TEXT("SaveProfilerStats to another extension"), TEXT("is not a .ue_eqs file"), [&WrongExtension] { UEnvironmentQueryDebugSubsystem::SaveProfilerStats(WrongExtension); });
	TestRaises(*this, TEXT("LoadProfilerStats from another extension"), TEXT("is not a .ue_eqs file"), [&WrongExtension] { UEnvironmentQueryDebugSubsystem::LoadProfilerStats(WrongExtension); });
	const FString MissingDirectory = FPaths::Combine(Directory, TEXT("Missing"), TEXT("Stats.ue_eqs"));
	TestRaises(*this, TEXT("SaveProfilerStats into a missing directory"), TEXT("does not exist"), [&MissingDirectory] { UEnvironmentQueryDebugSubsystem::SaveProfilerStats(MissingDirectory); });
	TestRaises(*this, TEXT("LoadProfilerStats from a missing file"), TEXT("no file at"), [&MissingDirectory] { UEnvironmentQueryDebugSubsystem::LoadProfilerStats(MissingDirectory); });

	// a read-only target is not replaced, and the save leaves no temporary file behind
	const FString ReadOnlyPath = FPaths::Combine(Directory, TEXT("ReadOnly.ue_eqs"));
	UEnvironmentQueryDebugSubsystem::SaveProfilerStats(ReadOnlyPath);
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	PlatformFile.SetReadOnly(*ReadOnlyPath, true);
	TestRaises(*this, TEXT("SaveProfilerStats over a read-only file"), TEXT("could not replace"), [&ReadOnlyPath] { UEnvironmentQueryDebugSubsystem::SaveProfilerStats(ReadOnlyPath); });
	PlatformFile.SetReadOnly(*ReadOnlyPath, false);
	TArray<FString> TempFiles;
	IFileManager::Get().FindFiles(TempFiles, *FPaths::Combine(Directory, TEXT("*.tmp")), /*Files*/true, /*Directories*/false);
	TestEqual(TEXT("A failed save leaves no temporary file"), TempFiles.Num(), 0);

	const int32 NumRowsBeforeRefusedLoads = UEnvironmentQueryDebugSubsystem::GetProfilerStats().Num();
	const FString TruncatedPath = FPaths::Combine(Directory, TEXT("Truncated.ue_eqs"));
	WriteFile(TruncatedPath, { 1, 0 });
	TestRaises(*this, TEXT("LoadProfilerStats from a file shorter than its header"), TEXT("truncated"), [&TruncatedPath] { UEnvironmentQueryDebugSubsystem::LoadProfilerStats(TruncatedPath); });
	const FString NegativePath = FPaths::Combine(Directory, TEXT("Negative.ue_eqs"));
	WriteFile(NegativePath, Int32Bytes(-1));
	TestRaises(*this, TEXT("LoadProfilerStats from a file with a negative record count"), TEXT("truncated"), [&NegativePath] { UEnvironmentQueryDebugSubsystem::LoadProfilerStats(NegativePath); });
	const FString OvercountPath = FPaths::Combine(Directory, TEXT("Overcount.ue_eqs"));
	WriteFile(OvercountPath, Int32Bytes(1000));
	TestRaises(*this, TEXT("LoadProfilerStats from a file with more records than it can hold"), TEXT("truncated"), [&OvercountPath] { UEnvironmentQueryDebugSubsystem::LoadProfilerStats(OvercountPath); });
	TestEqual(TEXT("A refused load keeps the recorded stats"), UEnvironmentQueryDebugSubsystem::GetProfilerStats().Num(), NumRowsBeforeRefusedLoads);
	return true;
}

#endif // USE_EQS_DEBUGGER

#endif // WITH_DEV_AUTOMATION_TESTS
