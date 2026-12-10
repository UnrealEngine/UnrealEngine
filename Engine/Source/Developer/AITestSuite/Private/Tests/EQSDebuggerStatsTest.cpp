// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EnvironmentQuery/EnvQueryManager.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS && USE_EQS_DEBUGGER

namespace UE::AITestSuite::Private
{
	FEQSDebugger::FStatsInfo MakeStatsWithTicks(const int32 NumTicks, const uint16 FirstTickEntry, const uint16 LastTickEntry)
	{
		FEQSDebugger::FStatsInfo Stats;
		Stats.TotalAvgCount = 1;
		Stats.TickPct.AddZeroed(NumTicks);
		Stats.FirstTickEntry = FirstTickEntry;
		Stats.LastTickEntry = LastTickEntry;
		return Stats;
	}

	TMap<FName, FEQSDebugger::FStatsInfo> MakePreviousStats()
	{
		TMap<FName, FEQSDebugger::FStatsInfo> Stats;
		Stats.Add(TEXT("Previous"), MakeStatsWithTicks(2, 0, 1));
		return Stats;
	}

	void WriteInt32File(const FString& Path, const int32 Value)
	{
		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(sizeof(Value));
		FMemory::Memcpy(Bytes.GetData(), &Value, sizeof(Value));
		FFileHelper::SaveArrayToFile(Bytes, *Path);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAITest_EQSDebuggerLoadStats, "System.AI.EQS.DebuggerStats.LoadStats",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAITest_EQSDebuggerLoadStats::RunTest(const FString& Parameters)
{
	using namespace UE::AITestSuite::Private;

	// the stats are process-wide: put the user's back when done
	const TMap<FName, FEQSDebugger::FStatsInfo> UserStats = UEnvQueryManager::DebuggerStats;
	const FString Directory = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPaths::AutomationTransientDir(), FString::Printf(TEXT("EQSDebuggerStatsTest_%s"), *FGuid::NewGuid().ToString())));
	IFileManager::Get().MakeDirectory(*Directory, /*Tree*/true);
	ON_SCOPE_EXIT
	{
		UEnvQueryManager::DebuggerStats = UserStats;
		IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists*/false, /*Tree*/true);
	};

	AddExpectedMessagePlain(TEXT("EQS debugger data not loaded"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 4);
	// the file reader logs each read past the end of the truncated and the short-header file
	AddExpectedError(TEXT("Requested read of .*EQSDebuggerStatsTest_"), EAutomationExpectedErrorFlags::Contains, 0);

	// a valid file replaces the stats, a record without tick data included
	UEnvQueryManager::DebuggerStats.Reset();
	UEnvQueryManager::DebuggerStats.Add(TEXT("Valid"), MakeStatsWithTicks(4, 0, 3));
	UEnvQueryManager::DebuggerStats.Add(TEXT("NoTicks"), FEQSDebugger::FStatsInfo());
	const FString ValidPath = FPaths::Combine(Directory, TEXT("Valid.ue_eqs"));
	FEQSDebugger::SaveStats(ValidPath);

	UEnvQueryManager::DebuggerStats = MakePreviousStats();
	FEQSDebugger::LoadStats(ValidPath);
	TestEqual(TEXT("A valid file loads both records"), UEnvQueryManager::DebuggerStats.Num(), 2);
	TestFalse(TEXT("and replaces the previous stats"), UEnvQueryManager::DebuggerStats.Contains(TEXT("Previous")));
	const FEQSDebugger::FStatsInfo* Valid = UEnvQueryManager::DebuggerStats.Find(TEXT("Valid"));
	if (TestNotNull(TEXT("The record with tick data loads"), Valid))
	{
		TestEqual(TEXT("The record with tick data keeps its samples"), Valid->TickPct.Num(), 4);
		TestEqual(TEXT("The record with tick data keeps its first tick"), Valid->FirstTickEntry, static_cast<uint16>(0));
		TestEqual(TEXT("The record with tick data keeps its last tick"), Valid->LastTickEntry, static_cast<uint16>(3));
	}
	TestTrue(TEXT("The record without tick data loads"), UEnvQueryManager::DebuggerStats.Contains(TEXT("NoTicks")));

	// a file of no records loads and empties the stats
	const FString EmptyPath = FPaths::Combine(Directory, TEXT("Empty.ue_eqs"));
	WriteInt32File(EmptyPath, 0);
	UEnvQueryManager::DebuggerStats = MakePreviousStats();
	FEQSDebugger::LoadStats(EmptyPath);
	TestEqual(TEXT("A file of no records empties the stats"), UEnvQueryManager::DebuggerStats.Num(), 0);

	// the valid file cut short in its last record
	TArray<uint8> ValidBytes;
	FFileHelper::LoadFileToArray(ValidBytes, *ValidPath);
	const FString TruncatedPath = FPaths::Combine(Directory, TEXT("Truncated.ue_eqs"));
	constexpr int32 RecordCountSize = sizeof(int32);
	// cuts the last record's LastTickEntry and part of its FirstTickEntry
	constexpr int32 NumBytesToCut = 3;
	if (TestTrue(TEXT("The valid file has a record to cut"), ValidBytes.Num() > RecordCountSize + NumBytesToCut))
	{
		ValidBytes.SetNum(ValidBytes.Num() - NumBytesToCut);
		FFileHelper::SaveArrayToFile(ValidBytes, *TruncatedPath);
	}

	// a whole record whose tick range ends past its samples
	UEnvQueryManager::DebuggerStats.Reset();
	UEnvQueryManager::DebuggerStats.Add(TEXT("BadTickRange"), MakeStatsWithTicks(4, 0, 4));
	const FString BadTickRangePath = FPaths::Combine(Directory, TEXT("BadTickRange.ue_eqs"));
	FEQSDebugger::SaveStats(BadTickRangePath);

	const FString ShortHeaderPath = FPaths::Combine(Directory, TEXT("ShortHeader.ue_eqs"));
	FFileHelper::SaveArrayToFile(TArray<uint8>{ 1, 0 }, *ShortHeaderPath);
	const FString NegativePath = FPaths::Combine(Directory, TEXT("Negative.ue_eqs"));
	WriteInt32File(NegativePath, -1);

	const TPair<const TCHAR*, FString> RejectedFiles[] = {
		{ TEXT("A truncated file"), TruncatedPath },
		{ TEXT("A record with its tick range past its samples"), BadTickRangePath },
		{ TEXT("A file shorter than its record-count header"), ShortHeaderPath },
		{ TEXT("A negative record count"), NegativePath },
	};
	for (const TPair<const TCHAR*, FString>& Rejected : RejectedFiles)
	{
		TestTrue(FString::Printf(TEXT("%s was written"), Rejected.Key), IFileManager::Get().FileExists(*Rejected.Value));
		UEnvQueryManager::DebuggerStats = MakePreviousStats();
		FEQSDebugger::LoadStats(Rejected.Value);
		TestEqual(FString::Printf(TEXT("%s leaves one record"), Rejected.Key), UEnvQueryManager::DebuggerStats.Num(), 1);
		TestTrue(FString::Printf(TEXT("%s keeps the previous record"), Rejected.Key), UEnvQueryManager::DebuggerStats.Contains(TEXT("Previous")));
	}

	return true;
}

#if USE_EQS_TICKLOADDATA
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAITest_EQSDebuggerStoreTickTimeAfterLoad, "System.AI.EQS.DebuggerStats.StoreTickTimeAfterLoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAITest_EQSDebuggerStoreTickTimeAfterLoad::RunTest(const FString& Parameters)
{
	using namespace UE::AITestSuite::Private;

	const TMap<FName, FEQSDebugger::FStatsInfo> UserStats = UEnvQueryManager::DebuggerStats;
	ON_SCOPE_EXIT
	{
		UEnvQueryManager::DebuggerStats = UserStats;
	};

	// records that pass LoadStats with a LastTickEntry past the 0x4000 samples StoreTickTime records
	constexpr int32 NumRecordedTicks = 0x4000;
	const TPair<const TCHAR*, FEQSDebugger::FStatsInfo> LoadedRecords[] = {
		{ TEXT("A range within more samples than are recorded"), MakeStatsWithTicks(NumRecordedTicks + 1, 0, NumRecordedTicks) },
		{ TEXT("An empty range ending past the recorded samples"), MakeStatsWithTicks(NumRecordedTicks, MAX_uint16, NumRecordedTicks + 5) },
	};
	for (const TPair<const TCHAR*, FEQSDebugger::FStatsInfo>& Loaded : LoadedRecords)
	{
		FEnvQueryInstance QueryInstance;
		QueryInstance.QueryName = TEXT("LoadedRange");
		UEnvQueryManager::DebuggerStats.Reset();
		UEnvQueryManager::DebuggerStats.Add(*QueryInstance.QueryName, Loaded.Value);

		FEQSDebugger Debugger;
		Debugger.StoreTickTime(QueryInstance, /*TickTime*/0.001, /*MaxTickTime*/0.01);

		const FEQSDebugger::FStatsInfo* Stats = UEnvQueryManager::DebuggerStats.Find(*QueryInstance.QueryName);
		if (TestNotNull(FString::Printf(TEXT("%s: the ticked record exists"), Loaded.Key), Stats))
		{
			TestEqual(FString::Printf(TEXT("%s: StoreTickTime records NumRecordedTicks samples"), Loaded.Key), Stats->TickPct.Num(), NumRecordedTicks);
			TestTrue(FString::Printf(TEXT("%s: the tick range lies within the recorded samples"), Loaded.Key),
				Stats->LastTickEntry < Stats->TickPct.Num());
		}
	}

	return true;
}
#endif // USE_EQS_TICKLOADDATA

#endif // WITH_DEV_AUTOMATION_TESTS && USE_EQS_DEBUGGER
