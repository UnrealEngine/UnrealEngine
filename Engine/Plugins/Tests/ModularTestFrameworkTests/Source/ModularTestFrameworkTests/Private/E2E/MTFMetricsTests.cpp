// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFMetricsTests.h"

#include "Async/Async.h"
#include "E2E/MTFEnv.h"
#include "E2E/MTFMetrics.h"
#include "E2E/MTFOpMacros.h"
#include "E2E/MTFOpStatsTestHook.h"
#include "E2E/MTFRoles.h"
#include "E2E/MTFStateChannels.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"
#include "ModularTestSuite.h"

#include <limits>

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFMetricsTests)

namespace
{
	const TCHAR* const MetricsKillSwitchCVarName = TEXT("MTF.E2E.Metrics");

	FMTFMetricEntry MakeEntry(const TCHAR* Name, EMTFMetricKind Kind, double Value, double UpdateSeconds = 0.0)
	{
		FMTFMetricEntry Entry;
		Entry.Name = FName(Name);
		Entry.Kind = static_cast<uint8>(Kind);
		Entry.Value = Value;
		Entry.UpdateSeconds = UpdateSeconds;
		return Entry;
	}

	// Set by the first test of the leak pair, taken by the second.
	bool bLeakPairWriterRan = false;

	bool FindValue(TConstArrayView<FMTFMetricEntry> Entries, const TCHAR* Name, double& OutValue)
	{
		for (const FMTFMetricEntry& Entry : Entries)
		{
			if (Entry.Name == FName(Name))
			{
				OutValue = Entry.Value;
				return true;
			}
		}
		return false;
	}

	double GetValueOrNaN(TConstArrayView<FMTFMetricEntry> Entries, const TCHAR* Name)
	{
		double Value = 0.0;
		return FindValue(Entries, Name, Value) ? Value : std::numeric_limits<double>::quiet_NaN();
	}

#if !UE_BUILD_SHIPPING
	UE::MTF::FMTFMetricsTestSnapshot MakeSnapshot(int32 WorkerIndex, int64 Sequence, double ReceiveSeconds, double CounterValue, double MaxValue, double LastValue)
	{
		UE::MTF::FMTFMetricsTestSnapshot Snapshot;
		Snapshot.WorkerIndex = WorkerIndex;
		Snapshot.Sequence = Sequence;
		Snapshot.ReceiveSeconds = ReceiveSeconds;
		Snapshot.Entries.Add(MakeEntry(TEXT("Store.Counter"), EMTFMetricKind::Counter, CounterValue));
		Snapshot.Entries.Add(MakeEntry(TEXT("Store.Max"), EMTFMetricKind::Max, MaxValue));
		Snapshot.Entries.Add(MakeEntry(TEXT("Store.Last"), EMTFMetricKind::Last, LastValue));
		return Snapshot;
	}

	UE::MTF::FMTFMetricsTestSnapshot MakeLastSnapshot(int32 WorkerIndex, int64 Sequence, double ReceiveSeconds, double LastValue, double UpdateSeconds)
	{
		UE::MTF::FMTFMetricsTestSnapshot Snapshot;
		Snapshot.WorkerIndex = WorkerIndex;
		Snapshot.Sequence = Sequence;
		Snapshot.ReceiveSeconds = ReceiveSeconds;
		Snapshot.Entries.Add(MakeEntry(TEXT("Store.Last"), EMTFMetricKind::Last, LastValue, UpdateSeconds));
		return Snapshot;
	}

	TArray<UE::MTF::FMTFOpStatsTestSample> MakeOpSamples()
	{
		TArray<UE::MTF::FMTFOpStatsTestSample> Samples;
		Samples.Add({ FName(TEXT("MetricsOp")), 100, 200, 0.01 });
		return Samples;
	}
#endif
}

MTF_DEFINE_SERVER_OPERATION(UMTFMetrics_ServerOps, bool, RecordMetrics, double, Delta, double, Candidate)

bool UMTFMetrics_ServerOps::RecordMetrics_Impl(double Delta, double Candidate)
{
	const bool bCounter = UE::MTF::AddMetricCounter(FName(TEXT("MetricsE2E.Counter")), Delta);
	const bool bMax = UE::MTF::RecordMetricMax(FName(TEXT("MetricsE2E.Peak")), Candidate);
	const bool bLast = UE::MTF::SetMetricLast(FName(TEXT("MetricsE2E.Level")), Candidate);
	return bCounter && bMax && bLast;
}

void UMTFMetrics_Set_Aggregation::RunTest_Implementation(UModularTestSuite* Suite)
{
	FMTFMetricSet Set;
	TEST_ASSERT_TRUE(TEXT("a new set is empty"), Set.IsEmpty());

	const FName CounterName(TEXT("Set.Counter"));
	TEST_ASSERT_TRUE(TEXT("first counter value"), Set.Add(CounterName, EMTFMetricKind::Counter, 2.0));
	TEST_ASSERT_TRUE(TEXT("second counter value"), Set.Add(CounterName, EMTFMetricKind::Counter, 3.0));
	double Value = 0.0;
	TEST_REQUIRE_TRUE(TEXT("counter found"), Set.Find(CounterName, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("counter sums"), static_cast<float>(Value), 5.0f);

	const FName MaxName(TEXT("Set.Max"));
	TEST_ASSERT_TRUE(TEXT("first max value"), Set.Add(MaxName, EMTFMetricKind::Max, -4.0));
	TEST_ASSERT_TRUE(TEXT("lower max value"), Set.Add(MaxName, EMTFMetricKind::Max, -7.0));
	TEST_REQUIRE_TRUE(TEXT("max found"), Set.Find(MaxName, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("max keeps the largest, also below zero"), static_cast<float>(Value), -4.0f);
	TEST_ASSERT_TRUE(TEXT("higher max value"), Set.Add(MaxName, EMTFMetricKind::Max, 6.5));
	TEST_REQUIRE_TRUE(TEXT("max found again"), Set.Find(MaxName, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("max takes a higher value"), static_cast<float>(Value), 6.5f);

	const FName LastName(TEXT("Set.Last"));
	TEST_ASSERT_TRUE(TEXT("last value 1"), Set.Add(LastName, EMTFMetricKind::Last, 1.0));
	TEST_ASSERT_TRUE(TEXT("last value 9"), Set.Add(LastName, EMTFMetricKind::Last, 9.0));
	TEST_ASSERT_TRUE(TEXT("last value 3"), Set.Add(LastName, EMTFMetricKind::Last, 3.0));
	TEST_REQUIRE_TRUE(TEXT("last found"), Set.Find(LastName, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("last keeps the latest value"), static_cast<float>(Value), 3.0f);

	TEST_ASSERT_FALSE(TEXT("a metric of another kind is refused"), Set.Add(CounterName, EMTFMetricKind::Max, 100.0));
	TEST_REQUIRE_TRUE(TEXT("counter found after the refused add"), Set.Find(CounterName, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("a refused add leaves the value"), static_cast<float>(Value), 5.0f);
	TEST_ASSERT_FALSE(TEXT("unknown metric is not found"), Set.Find(FName(TEXT("Set.Unknown")), Value));

	Set.Reset();
	TEST_ASSERT_TRUE(TEXT("reset empties the set"), Set.IsEmpty());
}

void UMTFMetrics_Set_MergeAndOrder::RunTest_Implementation(UModularTestSuite* Suite)
{
	FMTFMetricSet Set;
	Set.Add(FName(TEXT("z.counter")), EMTFMetricKind::Counter, 1.0);
	Set.Add(FName(TEXT("a.max")), EMTFMetricKind::Max, 2.0);

	TArray<FMTFMetricEntry> Incoming;
	Incoming.Add(MakeEntry(TEXT("z.counter"), EMTFMetricKind::Counter, 4.0));
	Incoming.Add(MakeEntry(TEXT("a.max"), EMTFMetricKind::Max, 1.0));
	Incoming.Add(MakeEntry(TEXT("m.last"), EMTFMetricKind::Last, 8.0));
	Incoming.Add(MakeEntry(TEXT("z.counter"), EMTFMetricKind::Last, 100.0));
	Set.Merge(Incoming);

	TArray<FMTFMetricEntry> Entries;
	Set.ToEntries(Entries);
	TEST_REQUIRE_EQUAL_INT(TEXT("three metrics"), Entries.Num(), 3);
	TEST_ASSERT_EQUAL_NAME(TEXT("entries are sorted by name, first"), Entries[0].Name, FName(TEXT("a.max")));
	TEST_ASSERT_EQUAL_NAME(TEXT("entries are sorted by name, second"), Entries[1].Name, FName(TEXT("m.last")));
	TEST_ASSERT_EQUAL_NAME(TEXT("entries are sorted by name, third"), Entries[2].Name, FName(TEXT("z.counter")));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("merged counter sums"), static_cast<float>(Entries[2].Value), 5.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("merged max keeps the largest"), static_cast<float>(Entries[0].Value), 2.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("merged new entry is stored"), static_cast<float>(Entries[1].Value), 8.0f);
	TEST_ASSERT_EQUAL_INT(TEXT("an entry of another kind is skipped"), static_cast<int32>(Entries[2].Kind), static_cast<int32>(EMTFMetricKind::Counter));
}

void UMTFMetrics_Registry_RecordAndRead::RunTest_Implementation(UModularTestSuite* Suite)
{
	UE::MTF::ResetControllerMetrics();
	ON_SCOPE_EXIT
	{
		UE::MTF::ResetControllerMetrics();
	};

	const FName Hits(TEXT("MetricsUnit.Hits"));
	const FName Peak(TEXT("MetricsUnit.Peak"));
	const FName Level(TEXT("MetricsUnit.Level"));

	double Value = 0.0;
	TEST_ASSERT_FALSE(TEXT("nothing is found before a metric is recorded"), UE::MTF::GetControllerMetric(Hits, Value));
	FString Line;
	TEST_ASSERT_FALSE(TEXT("no summary line before a metric is recorded"), UE::MTF::GetControllerMetricsSummaryLine(TEXT("Unit"), Line));

	TEST_ASSERT_TRUE(TEXT("counter, default delta"), UE::MTF::AddMetricCounter(Hits));
	TEST_ASSERT_TRUE(TEXT("counter, delta 2.5"), UE::MTF::AddMetricCounter(Hits, 2.5));
	TEST_ASSERT_TRUE(TEXT("max 3"), UE::MTF::RecordMetricMax(Peak, 3.0));
	TEST_ASSERT_TRUE(TEXT("max 1"), UE::MTF::RecordMetricMax(Peak, 1.0));
	TEST_ASSERT_TRUE(TEXT("last 7"), UE::MTF::SetMetricLast(Level, 7.0));
	TEST_ASSERT_TRUE(TEXT("last 2"), UE::MTF::SetMetricLast(Level, 2.0));

	TEST_ASSERT_FALSE(TEXT("a None name is refused"), UE::MTF::AddMetricCounter(NAME_None));
	TEST_ASSERT_FALSE(TEXT("another kind on an existing name is refused"), UE::MTF::RecordMetricMax(Hits, 50.0));

	TEST_REQUIRE_TRUE(TEXT("counter is readable"), UE::MTF::GetControllerMetric(Hits, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("counter value"), static_cast<float>(Value), 3.5f);
	TEST_REQUIRE_TRUE(TEXT("max is readable"), UE::MTF::GetControllerMetric(Peak, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("max value"), static_cast<float>(Value), 3.0f);
	TEST_REQUIRE_TRUE(TEXT("last is readable"), UE::MTF::GetControllerMetric(Level, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("last value"), static_cast<float>(Value), 2.0f);

	TEST_REQUIRE_TRUE(TEXT("a summary line exists"), UE::MTF::GetControllerMetricsSummaryLine(TEXT("Unit"), Line));
	TEST_ASSERT_TRUE(TEXT("summary line shows the counter"), Line.Contains(TEXT("MetricsUnit.Hits=3.5 (counter)")));

	// Reading does not consume.
	TEST_ASSERT_TRUE(TEXT("a read leaves the value in place"), UE::MTF::GetControllerMetric(Hits, Value));
}

void UMTFMetrics_Reset_BetweenTests::RunTest_Implementation(UModularTestSuite* Suite)
{
	ON_SCOPE_EXIT
	{
		UE::MTF::ResetControllerMetrics();
	};

	const FName Hits(TEXT("MetricsUnit.ResetHits"));
	UE::MTF::ResetControllerMetrics();
	TEST_REQUIRE_TRUE(TEXT("first test records"), UE::MTF::AddMetricCounter(Hits, 4.0));

	double Value = 0.0;
	TEST_REQUIRE_TRUE(TEXT("first test reads"), UE::MTF::GetControllerMetric(Hits, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("first test value"), static_cast<float>(Value), 4.0f);

	UE::MTF::ResetControllerMetrics();
	TEST_ASSERT_FALSE(TEXT("the value is gone after the reset"), UE::MTF::GetControllerMetric(Hits, Value));
	FString Line;
	TEST_ASSERT_FALSE(TEXT("the summary line is gone after the reset"), UE::MTF::GetControllerMetricsSummaryLine(TEXT("Unit"), Line));

	TEST_REQUIRE_TRUE(TEXT("second test records"), UE::MTF::AddMetricCounter(Hits, 1.0));
	TEST_REQUIRE_TRUE(TEXT("second test reads"), UE::MTF::GetControllerMetric(Hits, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("the second test starts from zero"), static_cast<float>(Value), 1.0f);
}

void UMTFMetrics_Summary_Text::RunTest_Implementation(UModularTestSuite* Suite)
{
	TArray<FMTFMetricEntry> Entries;
	Entries.Add(MakeEntry(TEXT("a.count"), EMTFMetricKind::Counter, 5.0));
	Entries.Add(MakeEntry(TEXT("b.peak"), EMTFMetricKind::Max, 7.5));
	Entries.Add(MakeEntry(TEXT("c.level"), EMTFMetricKind::Last, -2.0));

	TEST_ASSERT_EQUAL_STRING(TEXT("summary line text"), UE::MTF::FormatMetricsSummaryLine(TEXT("TestLabel"), Entries), TEXT("MTF metrics TestLabel: a.count=5 (counter), b.peak=7.5 (max), c.level=-2 (last);"));
	TArray<FMTFMetricEntry> SingleEntry;
	SingleEntry.Add(Entries[0]);
	TEST_ASSERT_EQUAL_STRING(TEXT("one entry"), UE::MTF::FormatMetricsSummaryLine(TEXT("TestLabel"), SingleEntry), TEXT("MTF metrics TestLabel: a.count=5 (counter);"));
}

void UMTFMetrics_Summary_Placement::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	// Op stats are off by default; this test needs their line.
	IConsoleVariable* OpStatsCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("MTF.E2E.OpStats"));
	TEST_REQUIRE_TRUE(TEXT("op stats cvar exists"), OpStatsCvar != nullptr);
	const bool bPriorOpStats = OpStatsCvar->GetBool();
	ON_SCOPE_EXIT
	{
		OpStatsCvar->Set(bPriorOpStats, ECVF_SetByCode);
	};
	OpStatsCvar->Set(true, ECVF_SetByCode);

	TArray<FMTFMetricEntry> Local;
	Local.Add(MakeEntry(TEXT("Local.Hits"), EMTFMetricKind::Counter, 3.0));

	TArray<FString> Lines;
	TArray<FMTFMetricEntry> Combined;

	UE::MTF::BuildControllerSummaryLinesForTest(TEXT("Lbl"), MakeOpSamples(), TArray<UE::MTF::FMTFMetricsTestSnapshot>(), Local, Lines, Combined);
	TEST_REQUIRE_EQUAL_INT(TEXT("ops and metrics give two lines"), Lines.Num(), 2);
	TEST_ASSERT_TRUE(TEXT("the op stats line comes first"), Lines[0].StartsWith(TEXT("MTF op stats Lbl:")));
	TEST_ASSERT_TRUE(TEXT("the metrics line comes right after it"), Lines[1].StartsWith(TEXT("MTF metrics Lbl: Local.Hits=3 (counter)")));

	UE::MTF::BuildControllerSummaryLinesForTest(TEXT("Lbl"), TArray<UE::MTF::FMTFOpStatsTestSample>(), TArray<UE::MTF::FMTFMetricsTestSnapshot>(), Local, Lines, Combined);
	TEST_REQUIRE_EQUAL_INT(TEXT("metrics alone give one line"), Lines.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("it is the metrics line"), Lines[0].StartsWith(TEXT("MTF metrics Lbl:")));

	UE::MTF::BuildControllerSummaryLinesForTest(TEXT("Lbl"), MakeOpSamples(), TArray<UE::MTF::FMTFMetricsTestSnapshot>(), TArray<FMTFMetricEntry>(), Lines, Combined);
	TEST_REQUIRE_EQUAL_INT(TEXT("ops alone give one line"), Lines.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("it is the op stats line"), Lines[0].StartsWith(TEXT("MTF op stats Lbl:")));
	TEST_ASSERT_TRUE(TEXT("no metric values, no metrics text"), Combined.IsEmpty());

	UE::MTF::BuildControllerSummaryLinesForTest(TEXT("Lbl"), TArray<UE::MTF::FMTFOpStatsTestSample>(), TArray<UE::MTF::FMTFMetricsTestSnapshot>(), TArray<FMTFMetricEntry>(), Lines, Combined);
	TEST_ASSERT_EQUAL_INT(TEXT("nothing to report gives no line"), Lines.Num(), 0);
#endif
}

void UMTFMetrics_Store_CombinesWorkers::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	TArray<UE::MTF::FMTFMetricsTestSnapshot> Snapshots;
	Snapshots.Add(MakeSnapshot(0, 1, 1.0, 3.0, 5.0, 1.0));
	Snapshots.Add(MakeSnapshot(1, 1, 2.0, 4.0, 9.0, 2.0));
	// Worker 0 pushes again: its snapshot replaces the first one, it does not add to it.
	Snapshots.Add(MakeSnapshot(0, 2, 3.0, 10.0, 5.0, 7.0));
	// A replay and an older snapshot arrive late and are ignored.
	Snapshots.Add(MakeSnapshot(1, 1, 4.0, 999.0, 999.0, 999.0));
	Snapshots.Add(MakeSnapshot(0, 1, 5.0, 500.0, 500.0, 500.0));

	TArray<FString> Lines;
	TArray<FMTFMetricEntry> Combined;
	UE::MTF::BuildControllerSummaryLinesForTest(TEXT("Lbl"), TArray<UE::MTF::FMTFOpStatsTestSample>(), Snapshots, TArray<FMTFMetricEntry>(), Lines, Combined);

	TEST_ASSERT_EQUAL_INT(TEXT("three metrics"), Combined.Num(), 3);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("counters of the workers add up"), static_cast<float>(GetValueOrNaN(Combined, TEXT("Store.Counter"))), 14.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("max is the largest of the workers"), static_cast<float>(GetValueOrNaN(Combined, TEXT("Store.Max"))), 9.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("last comes from the worker heard from most recently"), static_cast<float>(GetValueOrNaN(Combined, TEXT("Store.Last"))), 7.0f);

	TArray<FMTFMetricEntry> Local;
	Local.Add(MakeEntry(TEXT("Store.Counter"), EMTFMetricKind::Counter, 1.0));
	Local.Add(MakeEntry(TEXT("Store.Last"), EMTFMetricKind::Last, 100.0));
	UE::MTF::BuildControllerSummaryLinesForTest(TEXT("Lbl"), TArray<UE::MTF::FMTFOpStatsTestSample>(), Snapshots, Local, Lines, Combined);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("values recorded in this process add to the counter"), static_cast<float>(GetValueOrNaN(Combined, TEXT("Store.Counter"))), 15.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("a process-local last value wins"), static_cast<float>(GetValueOrNaN(Combined, TEXT("Store.Last"))), 100.0f);
	TEST_REQUIRE_EQUAL_INT(TEXT("one metrics line"), Lines.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("the line lists the combined counter"), Lines[0].Contains(TEXT("Store.Counter=15 (counter)")));
#endif
}

void UMTFMetrics_KillSwitch_Off::RunTest_Implementation(UModularTestSuite* Suite)
{
	IConsoleVariable* KillSwitch = IConsoleManager::Get().FindConsoleVariable(MetricsKillSwitchCVarName);
	TEST_REQUIRE_TRUE(TEXT("kill switch cvar exists"), KillSwitch != nullptr);
	const int32 PriorValue = KillSwitch->GetInt();

	UE::MTF::ResetControllerMetrics();
	ON_SCOPE_EXIT
	{
		KillSwitch->Set(PriorValue, ECVF_SetByCode);
		UE::MTF::ResetControllerMetrics();
	};

	const FName Hits(TEXT("MetricsUnit.KillHits"));
	KillSwitch->Set(1, ECVF_SetByCode);
	TEST_ASSERT_TRUE(TEXT("metrics are enabled with the switch on"), UE::MTF::IsMetricsEnabled());
	TEST_REQUIRE_TRUE(TEXT("a record works with the switch on"), UE::MTF::AddMetricCounter(Hits, 2.0));

	KillSwitch->Set(0, ECVF_SetByCode);
	TEST_ASSERT_FALSE(TEXT("metrics are disabled with the switch off"), UE::MTF::IsMetricsEnabled());
	TEST_ASSERT_FALSE(TEXT("counter record refused"), UE::MTF::AddMetricCounter(Hits, 2.0));
	TEST_ASSERT_FALSE(TEXT("max record refused"), UE::MTF::RecordMetricMax(FName(TEXT("MetricsUnit.KillPeak")), 2.0));
	TEST_ASSERT_FALSE(TEXT("last record refused"), UE::MTF::SetMetricLast(FName(TEXT("MetricsUnit.KillLevel")), 2.0));

	double Value = 0.0;
	TEST_ASSERT_FALSE(TEXT("reads find nothing with the switch off"), UE::MTF::GetControllerMetric(Hits, Value));
	TArray<FMTFMetricEntry> Entries;
	UE::MTF::GetControllerMetrics(Entries);
	TEST_ASSERT_TRUE(TEXT("the entry list is empty with the switch off"), Entries.IsEmpty());
	FString Line;
	TEST_ASSERT_FALSE(TEXT("no summary line with the switch off"), UE::MTF::GetControllerMetricsSummaryLine(TEXT("Unit"), Line));

	KillSwitch->Set(1, ECVF_SetByCode);
	TEST_REQUIRE_TRUE(TEXT("the value recorded before is back with the switch on"), UE::MTF::GetControllerMetric(Hits, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("the refused record did not count"), static_cast<float>(Value), 2.0f);
}

void UMTFMetrics_E2E_WorkerToController::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFMetrics_ServerOps* Ops = RequireServerOps<UMTFMetrics_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	TEST_REQUIRE_TRUE(TEXT("server supports state push"), Server->SupportsStatePush());

	UE::MTF::ResetControllerMetrics();
	ON_SCOPE_EXIT
	{
		UE::MTF::ResetControllerMetrics();
	};

	const FName Counter(TEXT("MetricsE2E.Counter"));
	const FName Peak(TEXT("MetricsE2E.Peak"));
	const FName Level(TEXT("MetricsE2E.Level"));

	// The worker's values are reset at the end of every test, so an earlier test on this worker leaves nothing here.
	double Value = 0.0;
	TEST_REQUIRE_FALSE(TEXT("the controller knows no metric before the worker records one"), UE::MTF::GetControllerMetric(Counter, Value));

	TEST_REQUIRE_TRUE(TEXT("first record on the worker"), Ops->RecordMetrics(2.0, 5.0));
	TEST_REQUIRE_TRUE(TEXT("counter reaches the controller with the op reply"), UE::MTF::GetControllerMetric(Counter, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("counter holds the first delta"), static_cast<float>(Value), 2.0f);

	TEST_REQUIRE_TRUE(TEXT("second record on the worker"), Ops->RecordMetrics(3.0, 4.0));
	TEST_REQUIRE_TRUE(TEXT("counter is readable again"), UE::MTF::GetControllerMetric(Counter, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("counter sums on the worker"), static_cast<float>(Value), 5.0f);
	TEST_REQUIRE_TRUE(TEXT("max is readable"), UE::MTF::GetControllerMetric(Peak, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("max keeps the larger candidate"), static_cast<float>(Value), 5.0f);
	TEST_REQUIRE_TRUE(TEXT("last is readable"), UE::MTF::GetControllerMetric(Level, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("last is the latest candidate"), static_cast<float>(Value), 4.0f);

	FString Line;
	TEST_REQUIRE_TRUE(TEXT("the summary line exists"), UE::MTF::GetControllerMetricsSummaryLine(TEXT("E2E"), Line));
	TEST_ASSERT_TRUE(TEXT("the line starts with the label"), Line.StartsWith(TEXT("MTF metrics E2E:")));
	TEST_ASSERT_TRUE(TEXT("the line shows the max"), Line.Contains(TEXT("MetricsE2E.Peak=5 (max)")));
	TEST_ASSERT_TRUE(TEXT("the line shows the last value"), Line.Contains(TEXT("MetricsE2E.Level=4 (last)")));
	TEST_ASSERT_TRUE(TEXT("the line shows the counter"), Line.Contains(TEXT("MetricsE2E.Counter=")));
}

void UMTFMetrics_Store_LastByUpdateSeconds::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	// Worker 0 set its value last (20) but was heard from first; worker 1 set an older value (10) and was heard from later.
	TArray<UE::MTF::FMTFMetricsTestSnapshot> Snapshots;
	Snapshots.Add(MakeLastSnapshot(0, 1, 1.0, 5.0, 20.0));
	Snapshots.Add(MakeLastSnapshot(1, 1, 2.0, 9.0, 10.0));

	// The combined last value with one process-local entry (value 100, stamped LocalUpdateSeconds), or none for a negative stamp.
	const auto CombinedLast = [&Snapshots](double LocalUpdateSeconds)
	{
		TArray<FMTFMetricEntry> LocalEntries;
		if (LocalUpdateSeconds >= 0.0)
		{
			LocalEntries.Add(MakeEntry(TEXT("Store.Last"), EMTFMetricKind::Last, 100.0, LocalUpdateSeconds));
		}

		TArray<FString> Lines;
		TArray<FMTFMetricEntry> Combined;
		UE::MTF::BuildControllerSummaryLinesForTest(TEXT("Lbl"), TArray<UE::MTF::FMTFOpStatsTestSample>(), Snapshots, LocalEntries, Lines, Combined);
		return static_cast<float>(GetValueOrNaN(Combined, TEXT("Store.Last")));
	};

	TEST_ASSERT_EQUAL_FLOAT(TEXT("last comes from the newest update, not the newest receive"), CombinedLast(-1.0), 5.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("a process-local value older than a worker's does not win"), CombinedLast(15.0), 5.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("a newer process-local value wins"), CombinedLast(25.0), 100.0f);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("on equal stamps the process-local value wins"), CombinedLast(20.0), 100.0f);
#endif
}

void UMTFMetrics_Schema_NameCase::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	// A cooked build can keep another casing of a name than the editor does; the schema hash must not tell them apart.
	TEST_ASSERT_EQUAL_INT(TEXT("a name hashes the same in any case"), static_cast<int32>(UE::MTF::GetStateSchemaNameHashForTest(TEXT("Marker"))), static_cast<int32>(UE::MTF::GetStateSchemaNameHashForTest(TEXT("marker"))));
	TEST_ASSERT_TRUE(TEXT("different names still hash differently"), UE::MTF::GetStateSchemaNameHashForTest(TEXT("Marker")) != UE::MTF::GetStateSchemaNameHashForTest(TEXT("Marked")));
#endif
}

void UMTFMetrics_E2E_LeakPair1Write::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFMetrics_ServerOps* Ops = RequireServerOps<UMTFMetrics_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	TEST_REQUIRE_TRUE(TEXT("server supports state push"), Server->SupportsStatePush());

	// No reset of the worker here: the test-end reset is what the second test depends on.
	UE::MTF::ResetControllerMetrics();
	TEST_REQUIRE_TRUE(TEXT("record on the worker"), Ops->RecordMetrics(7.0, 9.0));

	double Value = 0.0;
	TEST_REQUIRE_TRUE(TEXT("the counter reaches the controller"), UE::MTF::GetControllerMetric(FName(TEXT("MetricsE2E.Counter")), Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("the counter holds the recorded delta"), static_cast<float>(Value), 7.0f);
	bLeakPairWriterRan = true;
}

void UMTFMetrics_E2E_LeakPair2Read::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	const bool bWriterRanBefore = bLeakPairWriterRan;
	bLeakPairWriterRan = false;
	if (!bWriterRanBefore)
	{
		// A skip, not a failure: the reader is valid on its own (a filtered run of this test alone has no writer). A suite run that reorders the pair loses the leak check, which the skip text names.
		MarkSkipped(TEXT("the first test of the leak pair did not run before this one in this suite run"));
		return;
	}

	UMTFMetrics_ServerOps* Ops = RequireServerOps<UMTFMetrics_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	UE::MTF::ResetControllerMetrics();
	const FName Counter(TEXT("MetricsE2E.Counter"));
	const FName Peak(TEXT("MetricsE2E.Peak"));

	double Value = 0.0;
	TEST_REQUIRE_FALSE(TEXT("the values of the first test are gone on the controller"), UE::MTF::GetControllerMetric(Counter, Value));

	// The first test recorded counter 7 and peak 9; the worker must start this test from zero.
	TEST_REQUIRE_TRUE(TEXT("record on the worker"), Ops->RecordMetrics(1.0, 2.0));
	TEST_REQUIRE_TRUE(TEXT("the counter is readable"), UE::MTF::GetControllerMetric(Counter, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("the counter does not carry the first test's delta"), static_cast<float>(Value), 1.0f);
	TEST_REQUIRE_TRUE(TEXT("the max is readable"), UE::MTF::GetControllerMetric(Peak, Value));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("the max does not carry the first test's peak"), static_cast<float>(Value), 2.0f);
}

MTF_DEFINE_SERVER_OPERATION(UMTFMetrics_ServerOps, bool, RecordMetricOffThread, double, Delta)

bool UMTFMetrics_ServerOps::RecordMetricOffThread_Impl(double Delta)
{
	Async(EAsyncExecution::ThreadPool, [Delta]()
	{
		FPlatformProcess::Sleep(0.2f);
		UE::MTF::AddMetricCounter(FName(TEXT("MetricsE2E.Counter")), Delta);
	});
	return true;
}

void UMTFMetrics_E2E_PushOnlyAfterRecord::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
#if !UE_BUILD_SHIPPING
	UMTFMetrics_ServerOps* Ops = RequireServerOps<UMTFMetrics_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	TEST_REQUIRE_TRUE(TEXT("server supports state push"), Server->SupportsStatePush());

	const auto TickControllerFor = [Env](double Seconds)
	{
		const double StartSeconds = FPlatformTime::Seconds();
		return Env->TickUntil(TEXT("controller clock"), [StartSeconds, Seconds]() { return (FPlatformTime::Seconds() - StartSeconds) >= Seconds; }, FMTFWaitOptions{ .MaxSeconds = Seconds + 30.0 });
	};

	UE::MTF::ResetControllerMetrics();
	TEST_REQUIRE_TRUE(TEXT("record on the worker"), Ops->RecordMetrics(1.0, 1.0));

	// Nothing is recorded now: a metrics channel pushed at 10 Hz regardless would add about 5 snapshots in 0.5 s.
	TEST_REQUIRE_TRUE(TEXT("controller ticks while the push settles"), TickControllerFor(0.3));
	const int32 CountBeforeQuiet = UE::MTF::GetControllerMetricSnapshotCountForTest();
	TEST_REQUIRE_TRUE(TEXT("controller ticks while nothing is recorded"), TickControllerFor(0.5));
	TEST_ASSERT_EQUAL_INT(TEXT("no metrics snapshot arrives while nothing is recorded"), UE::MTF::GetControllerMetricSnapshotCountForTest(), CountBeforeQuiet);

	// The op reply was taken before the record, so a snapshot after the op's own can only be a push.
	TEST_REQUIRE_TRUE(TEXT("the record task is started"), Ops->RecordMetricOffThread(4.0));
	const int32 CountAfterOp = UE::MTF::GetControllerMetricSnapshotCountForTest();
	const FName Counter(TEXT("MetricsE2E.Counter"));
	const bool bPushed = Env->TickUntil(TEXT("pushed metrics with the off-thread record"), [Counter, CountAfterOp]()
	{
		double Value = 0.0;
		return UE::MTF::GetControllerMetric(Counter, Value) && FMath::IsNearlyEqual(Value, 5.0) && (UE::MTF::GetControllerMetricSnapshotCountForTest() > CountAfterOp);
	}, FMTFWaitOptions{ .MaxSeconds = 10.0 });
	TEST_ASSERT_TRUE(TEXT("a value recorded off the game thread is pushed"), bPushed);
#endif
}
