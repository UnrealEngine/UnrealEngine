// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFOpStatsTests.h"

#include "E2E/MTFOpStatsTestHook.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "ModularTestSuite.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFOpStatsTests)

#if !UE_BUILD_SHIPPING
namespace
{
	// MTF.E2E.OpStats is off by default; the summary tests turn it on for their scope.
	struct FScopedOpStatsOn
	{
		FScopedOpStatsOn()
			: Cvar(IConsoleManager::Get().FindConsoleVariable(TEXT("MTF.E2E.OpStats")))
			, bPriorValue((Cvar != nullptr) && Cvar->GetBool())
		{
			if (Cvar != nullptr)
			{
				Cvar->Set(true, ECVF_SetByCode);
			}
		}

		~FScopedOpStatsOn()
		{
			if (Cvar != nullptr)
			{
				Cvar->Set(bPriorValue, ECVF_SetByCode);
			}
		}

		IConsoleVariable* Cvar;
		bool bPriorValue;
	};

	TArray<UE::MTF::FMTFOpStatsTestSample> MakeSamples()
	{
		TArray<UE::MTF::FMTFOpStatsTestSample> Samples;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Samples.Add({ FName(TEXT("StatsOpFrequent")), 100, 200, 0.01 });
		}
		Samples.Add({ FName(TEXT("StatsOpRare")), 50, 60, 0.02 });
		return Samples;
	}
}
#endif

void UMTFOpStats_ControllerLine::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	const FScopedOpStatsOn OpStatsOn;
	FString Line;
	bool bWindowReset = false;
	const bool bHadSummary = UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), false, MakeSamples(), 5, 2048, 2, Line, bWindowReset);
	TEST_REQUIRE_TRUE(TEXT("controller window with ops has a summary"), bHadSummary);
	TEST_ASSERT_TRUE(TEXT("controller line prefix"), Line.StartsWith(TEXT("MTF op stats StatsLabel: 4 ops,")));
	TEST_ASSERT_TRUE(TEXT("state push count and size"), Line.Contains(TEXT("state pushes 5 (2.0 KB)")));
	TEST_ASSERT_TRUE(TEXT("push gap count"), Line.Contains(TEXT("push gaps 2;")));
	TEST_ASSERT_TRUE(TEXT("top ops list the most frequent op with its count"), Line.Contains(TEXT("top: StatsOpFrequent 3")));
	TEST_ASSERT_TRUE(TEXT("top ops list the rare op"), Line.Contains(TEXT("StatsOpRare 1")));

	const int32 PushIndex = Line.Find(TEXT("state pushes"));
	const int32 TopIndex = Line.Find(TEXT("top:"));
	TEST_ASSERT_TRUE(TEXT("state pushes come before the top op list"), (PushIndex != INDEX_NONE) && (TopIndex != INDEX_NONE) && (PushIndex < TopIndex));
	TEST_ASSERT_TRUE(TEXT("a consumed window starts empty"), bWindowReset);
#endif
}

void UMTFOpStats_WorkerLine::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	const FScopedOpStatsOn OpStatsOn;
	FString Line;
	bool bWindowReset = false;
	const bool bHadSummary = UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), true, MakeSamples(), 5, 2048, 2, Line, bWindowReset);
	TEST_REQUIRE_TRUE(TEXT("worker window with ops has a summary"), bHadSummary);
	TEST_ASSERT_TRUE(TEXT("worker line prefix"), Line.StartsWith(TEXT("MTF worker op stats (StatsLabel): 4 ops,")));
	TEST_ASSERT_TRUE(TEXT("state push count and size"), Line.Contains(TEXT("state pushes 5 (2.0 KB)")));
	TEST_ASSERT_TRUE(TEXT("push gap count"), Line.Contains(TEXT("push gaps 2;")));
	TEST_ASSERT_TRUE(TEXT("top ops list the most frequent op with its count"), Line.Contains(TEXT("StatsOpFrequent 3")));
	TEST_ASSERT_TRUE(TEXT("a consumed window starts empty"), bWindowReset);
#endif
}

void UMTFOpStats_NoStatePushText::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	const FScopedOpStatsOn OpStatsOn;
	FString Line;
	bool bWindowReset = false;
	const bool bHadSummary = UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), false, MakeSamples(), 0, 0, 0, Line, bWindowReset);
	TEST_REQUIRE_TRUE(TEXT("window with ops has a summary"), bHadSummary);
	TEST_ASSERT_FALSE(TEXT("no state push text without pushes"), Line.Contains(TEXT("state pushes")));
	TEST_ASSERT_FALSE(TEXT("no push gap text without pushes"), Line.Contains(TEXT("push gaps")));
	TEST_ASSERT_TRUE(TEXT("top ops are still listed"), Line.Contains(TEXT("top: StatsOpFrequent 3")));
#endif
}

void UMTFOpStats_PushesWithoutOps::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	const FScopedOpStatsOn OpStatsOn;
	FString Line;
	bool bWindowReset = false;
	const bool bHadSummary = UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), false, TArray<UE::MTF::FMTFOpStatsTestSample>(), 3, 1024, 0, Line, bWindowReset);
	TEST_REQUIRE_TRUE(TEXT("pushes alone make a summary"), bHadSummary);
	TEST_ASSERT_TRUE(TEXT("zero ops"), Line.Contains(TEXT(" 0 ops,")));
	TEST_ASSERT_TRUE(TEXT("state push count and size"), Line.Contains(TEXT("state pushes 3 (1.0 KB)")));
	TEST_ASSERT_TRUE(TEXT("zero push gaps"), Line.Contains(TEXT("push gaps 0;")));
	TEST_ASSERT_TRUE(TEXT("a consumed window starts empty"), bWindowReset);
#endif
}

void UMTFOpStats_EmptyWindow::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	const FScopedOpStatsOn OpStatsOn;
	FString Line;
	bool bWindowReset = false;
	const bool bHadSummary = UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), false, TArray<UE::MTF::FMTFOpStatsTestSample>(), 0, 0, 0, Line, bWindowReset);
	TEST_ASSERT_FALSE(TEXT("an empty window has no summary"), bHadSummary);
	TEST_ASSERT_TRUE(TEXT("an empty window stays empty"), bWindowReset);
#endif
}

void UMTFOpStats_DeferredLine::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	const FScopedOpStatsOn OpStatsOn;
	FString PlainLine;
	bool bWindowReset = false;
	TEST_REQUIRE_TRUE(TEXT("plain worker window has a summary"), UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), true, MakeSamples(), 0, 0, 0, PlainLine, bWindowReset));
	TEST_ASSERT_FALSE(TEXT("no deferred fields when no deferral or schedule was used"), PlainLine.Contains(TEXT("deferred=")));

	UE::MTF::FMTFOpStatsDeferTestInput DeferInput;
	DeferInput.DeferredReplyCount = 3;
	DeferInput.TimeoutCount = 1;
	DeferInput.FramesPerReply = 12;
	DeferInput.ScheduledCount = 2;
	DeferInput.LateScheduledCount = 1;

	FString WorkerLine;
	TEST_REQUIRE_TRUE(TEXT("worker window with deferrals has a summary"), UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), true, MakeSamples(), 0, 0, 0, WorkerLine, bWindowReset, DeferInput));
	TEST_ASSERT_TRUE(TEXT("deferred fields with counts, frames and schedules"), WorkerLine.Contains(TEXT("deferred=3 timeouts=1 frames(avg/max)=12.0/12 scheduled=2 late=1;")));
	const int32 DeferredIndex = WorkerLine.Find(TEXT("deferred="));
	const int32 TopIndex = WorkerLine.Find(TEXT("top:"));
	TEST_ASSERT_TRUE(TEXT("deferred fields come before the top op list"), (DeferredIndex != INDEX_NONE) && (TopIndex != INDEX_NONE) && (DeferredIndex < TopIndex));
	TEST_ASSERT_TRUE(TEXT("a consumed window starts empty"), bWindowReset);

	// Schedules alone also print the fields.
	UE::MTF::FMTFOpStatsDeferTestInput ScheduleOnly;
	ScheduleOnly.ScheduledCount = 1;
	FString ScheduleLine;
	TEST_REQUIRE_TRUE(TEXT("schedule only window has a summary"), UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), true, MakeSamples(), 0, 0, 0, ScheduleLine, bWindowReset, ScheduleOnly));
	TEST_ASSERT_TRUE(TEXT("schedule only prints zero deferred replies"), ScheduleLine.Contains(TEXT("deferred=0 timeouts=0 frames(avg/max)=0.0/0 scheduled=1 late=0;")));

	// Controller: a deferred round trip counts as an op but stays out of the round trip percentiles.
	TArray<UE::MTF::FMTFOpStatsTestSample> Samples = MakeSamples();
	UE::MTF::FMTFOpStatsTestSample DeferredSample;
	DeferredSample.OpName = FName(TEXT("StatsOpDeferred(deferred)"));
	DeferredSample.Seconds = 5.0;
	DeferredSample.bDeferredRoundTrip = true;
	Samples.Add(DeferredSample);
	for (UE::MTF::FMTFOpStatsTestSample& Sample : Samples)
	{
		if (!Sample.bDeferredRoundTrip)
		{
			Sample.Seconds = 0.01;
		}
	}

	FString ControllerLine;
	TEST_REQUIRE_TRUE(TEXT("controller window has a summary"), UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), false, Samples, 0, 0, 0, ControllerLine, bWindowReset));
	TEST_ASSERT_TRUE(TEXT("the deferred round trip counts as an op"), ControllerLine.Contains(TEXT(": 5 ops,")));
	TEST_ASSERT_TRUE(TEXT("percentiles ignore the deferred round trip"), ControllerLine.Contains(TEXT("p50 10.0 ms p95 10.0 ms")));
	TEST_ASSERT_TRUE(TEXT("the deferred bucket is listed by name"), ControllerLine.Contains(TEXT("StatsOpDeferred(deferred) 1")));
#endif
}

void UMTFOpStats_KillSwitch_Off::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	IConsoleVariable* Cvar = IConsoleManager::Get().FindConsoleVariable(TEXT("MTF.E2E.OpStats"));
	TEST_REQUIRE_TRUE(TEXT("the cvar exists"), Cvar != nullptr);
	const bool bPriorValue = Cvar->GetBool();
	ON_SCOPE_EXIT
	{
		Cvar->Set(bPriorValue, ECVF_SetByCode);
	};

	FString Line;
	bool bWindowReset = false;
	Cvar->Set(false, ECVF_SetByCode);
	TEST_ASSERT_FALSE(TEXT("off: no op stats line"), UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), false, MakeSamples(), 0, 0, 0, Line, bWindowReset));
	TEST_ASSERT_TRUE(TEXT("off: the line stays empty"), Line.IsEmpty());

	// Everything is recorded while the cvar is off and it is switched on before the summary: nothing may have been kept.
	UE::MTF::FMTFOpStatsDeferTestInput Counters;
	Counters.DeferredReplyCount = 2;
	Counters.FramesPerReply = 5;
	Counters.ScheduledCount = 1;
	Counters.ResendCount = 3;
	Counters.bEnableBeforeConsume = true;
	Cvar->Set(false, ECVF_SetByCode);
	TEST_ASSERT_FALSE(TEXT("off: resends, state pushes, deferrals and schedules keep nothing"), UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), true, MakeSamples(), 4, 400, 1, Line, bWindowReset, Counters));

	Cvar->Set(true, ECVF_SetByCode);
	TEST_ASSERT_TRUE(TEXT("on again: the line is back"), UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), false, MakeSamples(), 0, 0, 0, Line, bWindowReset));
#endif
}

void UMTFOpStats_PercentileAndGapOnly::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	const FScopedOpStatsOn OpStatsOn;
	TArray<UE::MTF::FMTFOpStatsTestSample> Samples;
	for (int32 Index = 1; Index <= 20; ++Index)
	{
		Samples.Add({ FName(TEXT("StatsOpRamp")), 10, 10, Index * 0.001 });
	}

	FString Line;
	bool bWindowReset = false;
	TEST_REQUIRE_TRUE(TEXT("window with ops has a summary"), UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), false, Samples, 0, 0, 0, Line, bWindowReset));
	TEST_ASSERT_TRUE(TEXT("p50 is the 10th of 20 samples and p95 the 19th"), Line.Contains(TEXT("p50 10.0 ms p95 19.0 ms")));

	TEST_REQUIRE_TRUE(TEXT("push gaps alone make a summary"), UE::MTF::BuildOpStatsSummaryForTest(TEXT("StatsLabel"), false, TArray<UE::MTF::FMTFOpStatsTestSample>(), 0, 0, 2, Line, bWindowReset));
	TEST_ASSERT_TRUE(TEXT("the gap count is printed"), Line.Contains(TEXT("push gaps 2;")));
#endif
}
