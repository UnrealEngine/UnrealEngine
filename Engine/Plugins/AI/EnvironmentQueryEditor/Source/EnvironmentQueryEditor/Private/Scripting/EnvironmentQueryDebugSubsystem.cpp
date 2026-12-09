// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/EnvironmentQueryDebugSubsystem.h"

#include "BehaviorTree/BlackboardComponent.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "EnvironmentQuery/EnvQueryOption.h"
#include "EnvironmentQuery/EQSRenderingComponent.h"
#include "EnvironmentQuery/EQSTestingPawn.h"
#include "EnvironmentQuery/Generators/EnvQueryGenerator_Composite.h"
#include "HAL/FileManager.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"
#include "Templates/UniquePtr.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EnvironmentQueryDebugSubsystem)

namespace UE::EnvironmentQueryDebug::Private
{
	void RaiseScriptError(const FString& Message)
	{
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			UKismetSystemLibrary::RaiseScriptError(Message);
		}
		else
		{
			FFrame::KismetExecutionMessage(*Message, ELogVerbosity::Error);
		}
	}

#if USE_EQS_DEBUGGER
	/** The per-list cap of the viewport's item walk, EQSMaxItemsDrawn in EQSRenderingComponent.cpp (file-static there). */
	constexpr int32 MaxItemsDrawn = 10000;

	/** The extension the EQS editor's Load Stats and Save Stats dialogs filter on. */
	const TCHAR* const StatsFileExtension = TEXT("ue_eqs");

	/**
	 * The smallest record FEQSDebugger::SaveStats writes: an empty query name, then an FStatsInfo with empty profile data and no tick load.
	 * Follows operator<< of FEQSDebugger::FStatsInfo (EnvQueryManager.cpp) and of FEnvQueryDebugProfileData (EnvQueryTypes.cpp).
	 */
	constexpr int64 MinStatsRecordSize =
		sizeof(int32)	// empty FString: its length
		+ sizeof(int32)	// FStatsInfo version
		+ 3 * sizeof(int32)	// MostExpensive: version, OptionStats count, OptionData count
		+ sizeof(FEQSDebugger::FStatsInfo::MostExpensiveDuration)
		+ 3 * sizeof(int32)	// TotalAvgData: version, OptionStats count, OptionData count
		+ sizeof(FEQSDebugger::FStatsInfo::TotalAvgDuration)
		+ sizeof(FEQSDebugger::FStatsInfo::TotalAvgCount)
		+ sizeof(int32)	// TickPct count
		+ sizeof(FEQSDebugger::FStatsInfo::FirstTickEntry)
		+ sizeof(FEQSDebugger::FStatsInfo::LastTickEntry);

	bool CheckTestingPawn(const AEQSTestingPawn* TestingPawn, const TCHAR* FunctionName)
	{
		if (!IsValid(TestingPawn))
		{
			RaiseScriptError(FString::Printf(TEXT("%s needs an EQS testing pawn, not None"), FunctionName));
			return false;
		}
		if (TestingPawn->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || TestingPawn->GetWorld() == nullptr)
		{
			RaiseScriptError(FString::Printf(TEXT("%s: %s is a class default object or an archetype; pass a testing pawn placed in a level"),
				FunctionName, *TestingPawn->GetName()));
			return false;
		}
		return true;
	}

	/** The nesting depth UEnvQueryGenerator_Composite's own load-time check walks to. */
	constexpr int32 MaxCompositeDepth = 32;

	/** True when Composite holds, at any depth, a generator that can run async: the Composite does not pass that state on to the query. */
	bool HasAsyncChild(const UEnvQueryGenerator_Composite& Composite, const int32 Depth = 0)
	{
		if (Depth > MaxCompositeDepth)
		{
			return false;
		}
		for (const UEnvQueryGenerator* Child : Composite.Generators)
		{
			if (Child == nullptr)
			{
				continue;
			}
			if (Child->CanRunAsync())
			{
				return true;
			}
			const UEnvQueryGenerator_Composite* InnerComposite = Cast<UEnvQueryGenerator_Composite>(Child);
			if (InnerComposite && HasAsyncChild(*InnerComposite, Depth + 1))
			{
				return true;
			}
		}
		return false;
	}

	/** The range of TickPct the stats recorded; SEnvQueryProfiler indexes it without this check, and a loaded file can hold any value. */
	bool HasTickLoad(const FEQSDebugger::FStatsInfo& Stats)
	{
		return Stats.FirstTickEntry <= Stats.LastTickEntry && Stats.LastTickEntry < Stats.TickPct.Num();
	}

	/** One Profiler row, as SEnvQueryProfiler::BuildStatData computes it. */
	FEnvQueryProfilerEntry MakeProfilerEntry(const FName QueryName, const FEQSDebugger::FStatsInfo& Stats)
	{
		FEnvQueryProfilerEntry Entry;
		Entry.QueryName = QueryName;
		Entry.WorstTimeMs = static_cast<float>(Stats.MostExpensiveDuration * 1000.0);
		Entry.AverageTimeMs = Stats.TotalAvgCount > 0 ? static_cast<float>(Stats.TotalAvgDuration / Stats.TotalAvgCount * 1000.0) : 0.f;
		Entry.NumRuns = FMath::Max(0, Stats.TotalAvgCount);
		if (HasTickLoad(Stats))
		{
			for (int32 Idx = Stats.FirstTickEntry; Idx <= Stats.LastTickEntry; ++Idx)
			{
				Entry.AverageLoad += Stats.TickPct[Idx] / 255.0f;
			}
			Entry.AverageLoad /= (Stats.LastTickEntry - Stats.FirstTickEntry + 1);
		}
		return Entry;
	}

	/**
	 * The overlay of one generator or test step, as GetOverlayStatsHelper in EnvironmentQueryGraph.cpp computes it; false when the average
	 * run has no such step (the source indexes it unchecked).
	 */
	bool MakeProfilerStep(const FEQSDebugger::FStatsInfo& Stats, const int32 StatsOptionIdx, const int32 StepIdx, FEnvQueryProfilerStep& OutStep)
	{
		const TArray<FEnvQueryDebugProfileData::FStep>& AverageSteps = Stats.TotalAvgData.OptionStats[StatsOptionIdx].StepData;
		if (!AverageSteps.IsValidIndex(StepIdx))
		{
			return false;
		}
		OutStep.AverageTimeMs = 1000.0f * AverageSteps[StepIdx].ExecutionTime / Stats.TotalAvgCount;

		if (Stats.MostExpensive.OptionStats.IsValidIndex(StatsOptionIdx) && Stats.MostExpensive.OptionStats[StatsOptionIdx].StepData.IsValidIndex(StepIdx))
		{
			const FEnvQueryDebugProfileData::FStep& WorstStep = Stats.MostExpensive.OptionStats[StatsOptionIdx].StepData[StepIdx];
			OutStep.WorstTimeMs = WorstStep.ExecutionTime * 1000.0f;
			OutStep.WorstNumItems = WorstStep.NumProcessedItems;
		}
		return true;
	}

	/** Checks a stats file path as the Load Stats and Save Stats dialogs constrain it, and returns it made absolute. */
	TOptional<FString> CheckStatsFilePath(const FString& FilePath, const TCHAR* FunctionName)
	{
		if (FilePath.IsEmpty())
		{
			RaiseScriptError(FString::Printf(TEXT("%s needs a file path"), FunctionName));
			return {};
		}
		if (!FPaths::GetExtension(FilePath).Equals(StatsFileExtension, ESearchCase::IgnoreCase))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: %s is not a .%s file"), FunctionName, *FilePath, StatsFileExtension));
			return {};
		}
		return FPaths::ConvertRelativePathToFull(FilePath);
	}
#else
	const TCHAR* const CompiledOutMessage = TEXT("EQS debug data is compiled out of this build (Shipping or Test)");
#endif // USE_EQS_DEBUGGER
}

void UEnvironmentQueryDebugSubsystem::RunQueryPreview(AEQSTestingPawn* TestingPawn)
{
	using namespace UE::EnvironmentQueryDebug::Private;

#if USE_EQS_DEBUGGER
	if (!CheckTestingPawn(TestingPawn, TEXT("RunQueryPreview")))
	{
		return;
	}
	UEnvQuery* Query = TestingPawn->QueryTemplate;
	if (Query == nullptr)
	{
		RaiseScriptError(FString::Printf(TEXT("RunQueryPreview: %s has no QueryTemplate; set one first"), *TestingPawn->GetName()));
		return;
	}
	if (UEnvQueryManager::GetCurrent(TestingPawn->GetWorld()) == nullptr)
	{
		RaiseScriptError(FString::Printf(TEXT("RunQueryPreview: %s's world has no EQS manager (the world has no AI system)"), *TestingPawn->GetName()));
		return;
	}
	for (const UEnvQueryOption* Option : Query->GetOptions())
	{
		if (Option == nullptr)
		{
			RaiseScriptError(FString::Printf(TEXT("RunQueryPreview: %s has an empty option; open it in the EQS editor to repair it"), *Query->GetName()));
			return;
		}
		const UEnvQueryGenerator_Composite* Composite = Cast<UEnvQueryGenerator_Composite>(Option->Generator);
		if (Composite && HasAsyncChild(*Composite))
		{
			RaiseScriptError(FString::Printf(TEXT("RunQueryPreview: %s has a Composite generator holding a generator that runs async; ")
				TEXT("a Composite does not wait for it, so the preview would be wrong"), *Query->GetName()));
			return;
		}
	}

	// the parameters as the run will see them: CollectQueryParams adds the query's missing parameters and drops stale ones
	TArray<FAIDynamicParam> QueryConfig = TestingPawn->QueryConfig;
	Query->CollectQueryParams(*TestingPawn, QueryConfig);
	const bool bHasBlackboard = TestingPawn->FindComponentByClass<UBlackboardComponent>() != nullptr;
	for (const FAIDynamicParam& Param : QueryConfig)
	{
		if (Param.BBKey.IsSet() && !Param.bAllowBBKey)
		{
			RaiseScriptError(FString::Printf(TEXT("RunQueryPreview: query parameter %s of %s has a blackboard key set but does not allow one; clear BBKey in QueryConfig"),
				*Param.ParamName.ToString(), *TestingPawn->GetName()));
			return;
		}
		if (Param.BBKey.IsSet() && !bHasBlackboard)
		{
			RaiseScriptError(FString::Printf(TEXT("RunQueryPreview: query parameter %s of %s reads blackboard key %s, but the pawn has no blackboard component"),
				*Param.ParamName.ToString(), *TestingPawn->GetName(), *Param.BBKey.SelectedKeyName.ToString()));
			return;
		}
	}

	// what AEQSTestingPawn::OnEditorSelectionChanged does
	Query->CollectQueryParams(*TestingPawn, TestingPawn->QueryConfig);
	TestingPawn->RunEQSQuery();

	if (TestingPawn->GetStepResults().Num() == 0)
	{
		RaiseScriptError(FString::Printf(TEXT("RunQueryPreview: %s could not be instanced, so no step was recorded; see LogEQS"), *Query->GetName()));
		return;
	}
#else
	RaiseScriptError(FString::Printf(TEXT("RunQueryPreview: %s"), CompiledOutMessage));
#endif // USE_EQS_DEBUGGER
}

int32 UEnvironmentQueryDebugSubsystem::GetQueryPreviewStepCount(AEQSTestingPawn* TestingPawn)
{
	using namespace UE::EnvironmentQueryDebug::Private;

#if USE_EQS_DEBUGGER
	if (!CheckTestingPawn(TestingPawn, TEXT("GetQueryPreviewStepCount")))
	{
		return 0;
	}
	return TestingPawn->GetStepResults().Num();
#else
	RaiseScriptError(FString::Printf(TEXT("GetQueryPreviewStepCount: %s"), CompiledOutMessage));
	return 0;
#endif // USE_EQS_DEBUGGER
}

FEnvQueryPreviewStep UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(AEQSTestingPawn* TestingPawn, int32 StepIndex)
{
	using namespace UE::EnvironmentQueryDebug::Private;

	FEnvQueryPreviewStep Step;
#if USE_EQS_DEBUGGER
	if (!CheckTestingPawn(TestingPawn, TEXT("GetQueryPreviewStep")))
	{
		return Step;
	}
	const TArray<FEnvQueryInstance>& StepResults = TestingPawn->GetStepResults();
	if (StepResults.Num() == 0)
	{
		RaiseScriptError(FString::Printf(TEXT("GetQueryPreviewStep: %s has no recorded step; run the preview first (RunQueryPreview)"), *TestingPawn->GetName()));
		return Step;
	}
	if (StepIndex < INDEX_NONE || StepIndex >= StepResults.Num())
	{
		RaiseScriptError(FString::Printf(TEXT("GetQueryPreviewStep: StepIndex %d is outside 0..%d (or -1 for the last step)"), StepIndex, StepResults.Num() - 1));
		return Step;
	}

	Step.StepIndex = StepIndex == INDEX_NONE ? StepResults.Num() - 1 : StepIndex;
	const FEnvQueryInstance& Instance = StepResults[Step.StepIndex];
	const FEnvQueryDebugData& DebugData = Instance.DebugData;
	Step.OptionIndex = Instance.OptionIndex;
	Step.PerformedTestNames = DebugData.PerformedTestNames;
	Step.Status = Instance.GetRawStatus();

	// the array CollectEQSData reads passed items from; its valid entries, in order, are the passed items it collects
	const bool bUseMidResults = Instance.Items.Num() < DebugData.DebugItems.Num();
	const TArray<FEnvQueryItem>& PassedSource = bUseMidResults ? DebugData.DebugItems : Instance.Items;
	const bool bNoTestsPerformed = Instance.CurrentTest <= 0;
	Step.bTruncated = PassedSource.Num() > MaxItemsDrawn || DebugData.DebugItems.Num() > MaxItemsDrawn;

	// the pawn's viewport source passes the step as both result and instance; HighlightRangePct 1 keeps CollectEQSData's failed-item loop in bounds
	TArray<FDebugRenderSceneProxy::FSphere> Spheres;
	TArray<FDebugRenderSceneProxy::FText3d> Texts;
	TArray<EQSDebug::FDebugHelper> PassedHelpers;
	FEQSSceneProxy::CollectEQSData(&Instance, &Instance, 1.f, /*ShouldDrawFailedItems*/false, Spheres, Texts, PassedHelpers);

	// each collected passed item adds one helper and one label
	int32 SourceIndex = 0;
	for (int32 PassedIndex = 0; PassedIndex < PassedHelpers.Num(); ++PassedIndex)
	{
		while (SourceIndex < PassedSource.Num() && !PassedSource[SourceIndex].IsValid())
		{
			++SourceIndex;
		}
		FEnvQueryPreviewItem& Item = Step.Items.AddDefaulted_GetRef();
		Item.RawId = PassedHelpers[PassedIndex].RawId;
		Item.Location = PassedHelpers[PassedIndex].Location;
		Item.bPassed = true;
		Item.Score = (!bNoTestsPerformed && PassedSource.IsValidIndex(SourceIndex)) ? PassedSource[SourceIndex].Score : 0.f;
		Item.Label = Texts.IsValidIndex(PassedIndex) ? Texts[PassedIndex].Text : FString();
		++SourceIndex;
	}

	// with failed items on, the discarded ones follow the passed ones in the helper list
	Spheres.Reset();
	Texts.Reset();
	TArray<EQSDebug::FDebugHelper> AllHelpers;
	FEQSSceneProxy::CollectEQSData(&Instance, &Instance, 1.f, /*ShouldDrawFailedItems*/true, Spheres, Texts, AllHelpers);
	for (int32 HelperIndex = PassedHelpers.Num(); HelperIndex < AllHelpers.Num(); ++HelperIndex)
	{
		const EQSDebug::FDebugHelper& Helper = AllHelpers[HelperIndex];
		FEnvQueryPreviewItem& Item = Step.Items.AddDefaulted_GetRef();
		Item.RawId = Helper.RawId;
		Item.Location = Helper.Location;
		Item.bPassed = false;
		Item.FailedDescription = Helper.AdditionalInformation;
		// FDebugHelper::FailedScore is set only together with FailedTestIndex
		if (Helper.FailedTestIndex != INDEX_NONE)
		{
			Item.FailedTestIndex = Helper.FailedTestIndex;
			Item.FailedTestValue = Helper.FailedScore;
			Item.FailedTestName = DebugData.PerformedTestNames.IsValidIndex(Helper.FailedTestIndex) ? DebugData.PerformedTestNames[Helper.FailedTestIndex] : FString();
			Item.Label = Item.FailedTestName + FString::Printf(TEXT("(%d)"), Helper.FailedTestIndex);
		}
	}
#else
	RaiseScriptError(FString::Printf(TEXT("GetQueryPreviewStep: %s"), CompiledOutMessage));
#endif // USE_EQS_DEBUGGER
	return Step;
}

TArray<FEnvQueryProfilerEntry> UEnvironmentQueryDebugSubsystem::GetProfilerStats()
{
	using namespace UE::EnvironmentQueryDebug::Private;

	TArray<FEnvQueryProfilerEntry> Entries;
#if USE_EQS_DEBUGGER
	for (const TPair<FName, FEQSDebugger::FStatsInfo>& Record : UEnvQueryManager::DebuggerStats)
	{
		Entries.Add(MakeProfilerEntry(Record.Key, Record.Value));
	}
	Entries.Sort([](const FEnvQueryProfilerEntry& A, const FEnvQueryProfilerEntry& B) { return A.WorstTimeMs > B.WorstTimeMs; });
#else
	RaiseScriptError(FString::Printf(TEXT("GetProfilerStats: %s"), CompiledOutMessage));
#endif // USE_EQS_DEBUGGER
	return Entries;
}

FEnvQueryProfilerDetails UEnvironmentQueryDebugSubsystem::GetProfilerDetails(FName QueryName)
{
	using namespace UE::EnvironmentQueryDebug::Private;

	FEnvQueryProfilerDetails Details;
#if USE_EQS_DEBUGGER
	const FEQSDebugger::FStatsInfo* Stats = UEnvQueryManager::DebuggerStats.Find(QueryName);
	if (Stats == nullptr)
	{
		constexpr int32 MaxListedNames = 10;
		TArray<FString> RecordedNames;
		for (const TPair<FName, FEQSDebugger::FStatsInfo>& Record : UEnvQueryManager::DebuggerStats)
		{
			if (RecordedNames.Num() == MaxListedNames)
			{
				RecordedNames.Add(TEXT("..."));
				break;
			}
			RecordedNames.Add(Record.Key.ToString());
		}
		RaiseScriptError(FString::Printf(TEXT("GetProfilerDetails: no stats recorded for %s; recorded: %s"), *QueryName.ToString(),
			RecordedNames.Num() > 0 ? *FString::Join(RecordedNames, TEXT(", ")) : TEXT("none")));
		return Details;
	}
	if (Stats->TotalAvgCount <= 0)
	{
		RaiseScriptError(FString::Printf(TEXT("GetProfilerDetails: %s has no finished run recorded"), *QueryName.ToString()));
		return Details;
	}

	Details.Summary = MakeProfilerEntry(QueryName, *Stats);

	// as UEnvironmentQueryGraph::StoreProfilerStats, keyed by the recorded option indices instead of the graph's option nodes
	const FEnvQueryDebugProfileData& AverageData = Stats->TotalAvgData;
	if (AverageData.OptionStats.Num() > 0)
	{
		for (int32 StatsOptionIdx = 0; StatsOptionIdx < AverageData.OptionData.Num(); ++StatsOptionIdx)
		{
			const FEnvQueryDebugProfileData::FOptionData& OptionData = AverageData.OptionData[StatsOptionIdx];
			if (OptionData.OptionIdx == INDEX_NONE)
			{
				continue;
			}
			FEnvQueryProfilerOption& Option = Details.Options.AddDefaulted_GetRef();
			Option.OptionIndex = OptionData.OptionIdx;
			if (!AverageData.OptionStats.IsValidIndex(StatsOptionIdx))
			{
				continue;
			}
			Option.PickRate = 1.0f * AverageData.OptionStats[StatsOptionIdx].NumRuns / Stats->TotalAvgCount;

			const int32 NumSteps = AverageData.OptionStats[StatsOptionIdx].StepData.Num();
			for (int32 GeneratorIdx = 0; GeneratorIdx < OptionData.NumGenerators && GeneratorIdx < NumSteps; ++GeneratorIdx)
			{
				FEnvQueryProfilerStep Step;
				if (MakeProfilerStep(*Stats, StatsOptionIdx, GeneratorIdx, Step))
				{
					Step.bIsGenerator = true;
					Step.Index = GeneratorIdx;
					Step.GeneratorName = OptionData.GeneratorNames.IsValidIndex(GeneratorIdx) ? OptionData.GeneratorNames[GeneratorIdx] : NAME_None;
					Option.Steps.Add(Step);
				}
			}
			for (int32 Idx = 0; Idx < OptionData.TestIndices.Num(); ++Idx)
			{
				FEnvQueryProfilerStep Step;
				if (MakeProfilerStep(*Stats, StatsOptionIdx, Idx + OptionData.NumGenerators, Step))
				{
					Step.Index = OptionData.TestIndices[Idx];
					Option.Steps.Add(Step);
				}
			}
		}
	}

	if (HasTickLoad(*Stats))
	{
		for (int32 Idx = Stats->FirstTickEntry; Idx <= Stats->LastTickEntry; ++Idx)
		{
			Details.TickLoad.Add(Stats->TickPct[Idx] / 255.0f);
		}
	}
#else
	RaiseScriptError(FString::Printf(TEXT("GetProfilerDetails: %s"), CompiledOutMessage));
#endif // USE_EQS_DEBUGGER
	return Details;
}

void UEnvironmentQueryDebugSubsystem::SaveProfilerStats(const FString& FilePath)
{
	using namespace UE::EnvironmentQueryDebug::Private;

#if USE_EQS_DEBUGGER
	const TOptional<FString> FullPath = CheckStatsFilePath(FilePath, TEXT("SaveProfilerStats"));
	if (!FullPath.IsSet())
	{
		return;
	}
	IFileManager& FileManager = IFileManager::Get();
	const FString Directory = FPaths::GetPath(FullPath.GetValue());
	if (!FileManager.DirectoryExists(*Directory))
	{
		RaiseScriptError(FString::Printf(TEXT("SaveProfilerStats: directory %s does not exist"), *Directory));
		return;
	}
	// Move ignores EvenIfReadOnly, and a POSIX rename replaces a read-only file the Save Stats file writer cannot open
	if (FileManager.FileExists(*FullPath.GetValue()) && FileManager.IsReadOnly(*FullPath.GetValue()))
	{
		RaiseScriptError(FString::Printf(TEXT("SaveProfilerStats: could not replace %s: it is read-only"), *FullPath.GetValue()));
		return;
	}

	// FEQSDebugger::SaveStats fails silently; a temporary file shows whether it wrote, and keeps an existing file until it did
	const FString TempPath = FPaths::CreateTempFilename(*Directory, TEXT("EnvQueryStats"), TEXT(".tmp"));
	FEQSDebugger::SaveStats(TempPath);
	if (FileManager.FileSize(*TempPath) < static_cast<int64>(sizeof(int32)))
	{
		FileManager.Delete(*TempPath, /*RequireExists*/false, /*EvenReadOnly*/false, /*Quiet*/true);
		RaiseScriptError(FString::Printf(TEXT("SaveProfilerStats: could not write to %s; see LogEQS"), *Directory));
		return;
	}
	if (!FileManager.Move(*FullPath.GetValue(), *TempPath, /*Replace*/true, /*EvenIfReadOnly*/false, /*Attributes*/false, /*bDoNotRetryOrError*/true))
	{
		FileManager.Delete(*TempPath, /*RequireExists*/false, /*EvenReadOnly*/false, /*Quiet*/true);
		RaiseScriptError(FString::Printf(TEXT("SaveProfilerStats: could not replace %s (read-only or in use?)"), *FullPath.GetValue()));
		return;
	}
#else
	RaiseScriptError(FString::Printf(TEXT("SaveProfilerStats: %s"), CompiledOutMessage));
#endif // USE_EQS_DEBUGGER
}

void UEnvironmentQueryDebugSubsystem::LoadProfilerStats(const FString& FilePath)
{
	using namespace UE::EnvironmentQueryDebug::Private;

#if USE_EQS_DEBUGGER
	const TOptional<FString> FullPath = CheckStatsFilePath(FilePath, TEXT("LoadProfilerStats"));
	if (!FullPath.IsSet())
	{
		return;
	}
	IFileManager& FileManager = IFileManager::Get();
	const int64 FileSize = FileManager.FileSize(*FullPath.GetValue());
	if (FileSize < 0)
	{
		RaiseScriptError(FString::Printf(TEXT("LoadProfilerStats: no file at %s"), *FullPath.GetValue()));
		return;
	}

	// FEQSDebugger::LoadStats reports a rejected file only to the log; check the record count against the file size first so the script gets an error
	constexpr int64 HeaderSize = sizeof(int32);
	int32 NumRecords = INDEX_NONE;
	if (FileSize >= HeaderSize)
	{
		const TUniquePtr<FArchive> Reader(FileManager.CreateFileReader(*FullPath.GetValue()));
		if (!Reader)
		{
			RaiseScriptError(FString::Printf(TEXT("LoadProfilerStats: could not open %s"), *FullPath.GetValue()));
			return;
		}
		*Reader << NumRecords;
		Reader->Close();
	}
	if (FileSize < HeaderSize || NumRecords < 0 || NumRecords > (FileSize - HeaderSize) / MinStatsRecordSize)
	{
		RaiseScriptError(FString::Printf(TEXT("LoadProfilerStats: %s is not an EQS stats file, or is truncated (%lld bytes)"), *FullPath.GetValue(), FileSize));
		return;
	}

	FEQSDebugger::LoadStats(FullPath.GetValue());
#else
	RaiseScriptError(FString::Printf(TEXT("LoadProfilerStats: %s"), CompiledOutMessage));
#endif // USE_EQS_DEBUGGER
}
