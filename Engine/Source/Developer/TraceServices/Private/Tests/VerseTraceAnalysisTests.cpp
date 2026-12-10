// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Analyzers/VerseTraceAnalysis.h"
#include "CoreTypes.h"
#include "Misc/AutomationTest.h"

namespace UE::Insights::Automation
{

FString GetTraceServicesUnitTestBaseName();

namespace VerseTraceAnalysisTests
{
	using FVerseAnalyzer = TraceServices::FVerseAnalyzer;
	using FSampleTiming = TraceServices::FVerseAnalyzer::FSampleTiming;
	using FSampleGap = TraceServices::FVerseAnalyzer::FSampleGap;

	// Linux sleeps about 1.1 ms between sample requests.
	constexpr double SleepGap = 0.0011;
	constexpr double Epsilon = 1.0e-9;

	FSampleTiming MakeSample(double Time, double RunningSinceTime, double InSleepGap = SleepGap)
	{
		FSampleTiming Sample;
		Sample.Time = Time;
		Sample.SleepGap = InSleepGap;
		Sample.RunningSinceTime = RunningSinceTime;
		Sample.bHasRunningSince = true;
		return Sample;
	}

	// A sample from a trace older than RunningSince.
	FSampleTiming MakeOldSample(double Time)
	{
		FSampleTiming Sample;
		Sample.Time = Time;
		return Sample;
	}

	FSampleGap ComputeGap(FAutomationTestBase& Test, const TCHAR* What, const FSampleTiming* Previous, const FSampleTiming& Next)
	{
		const FSampleGap Gap = FVerseAnalyzer::ComputeSampleGap(Previous, Next);
		if (Previous)
		{
			Test.TestTrue(FString::Printf(TEXT("%s: previous sample ends at or after its time"), What), Gap.PreviousEndTime >= Previous->Time - Epsilon);
		}
		Test.TestTrue(FString::Printf(TEXT("%s: next sample starts at or after the previous end"), What), Gap.NextStartTime >= Gap.PreviousEndTime - Epsilon);
		Test.TestTrue(FString::Printf(TEXT("%s: next sample starts at or before its time"), What), Gap.NextStartTime <= Next.Time + Epsilon);
		return Gap;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseSampleGapTest, GetTraceServicesUnitTestBaseName() + TEXT("Verse.SampleGap"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FVerseSampleGapTest::RunTest(const FString& Parameters)
{
	using namespace VerseTraceAnalysisTests;

	{
		// The context has run Verse since before the previous sample: the next one is drawn back to it, however late it
		// came, as when a 20 ms native call returns.
		const FSampleTiming Previous = MakeSample(10.0, 9.0);
		const FSampleGap Gap = ComputeGap(*this, TEXT("Same run"), &Previous, MakeSample(10.0011, 9.0));
		TestEqual(TEXT("Same run: previous end"), Gap.PreviousEndTime, 10.0, Epsilon);
		TestEqual(TEXT("Same run: next start"), Gap.NextStartTime, 10.0, Epsilon);
		TestTrue(TEXT("Same run: stacks shared"), Gap.bShareStack);

		const FSampleGap Long = ComputeGap(*this, TEXT("Long native call"), &Previous, MakeSample(10.0202, 9.0));
		TestEqual(TEXT("Long native call: next start"), Long.NextStartTime, 10.0, Epsilon);
		TestTrue(TEXT("Long native call: stacks shared"), Long.bShareStack);
	}
	{
		// The context left the VM after the previous sample and came back 0.2 ms before the next one: the sample stands for
		// one sleep, neither the 50 ms outside Verse nor only the 0.2 ms back in it.
		const FSampleTiming Previous = MakeSample(10.0, 9.99);
		const FSampleGap Gap = ComputeGap(*this, TEXT("Short run"), &Previous, MakeSample(10.0502, 10.05));
		TestEqual(TEXT("Short run: previous end"), Gap.PreviousEndTime, 10.0, Epsilon);
		TestEqual(TEXT("Short run: next start"), Gap.NextStartTime, 10.0491, Epsilon);
		TestFalse(TEXT("Short run: stacks not shared"), Gap.bShareStack);
	}
	{
		// A 20 ms native call at the start of a run is drawn from the start of the run.
		const FSampleTiming Previous = MakeSample(10.0, 9.99);
		const FSampleGap Gap = ComputeGap(*this, TEXT("Native call starting a run"), &Previous, MakeSample(10.07, 10.05));
		TestEqual(TEXT("Native call starting a run: previous end"), Gap.PreviousEndTime, 10.0, Epsilon);
		TestEqual(TEXT("Native call starting a run: next start"), Gap.NextStartTime, 10.05, Epsilon);
		TestFalse(TEXT("Native call starting a run: stacks not shared"), Gap.bShareStack);
	}
	{
		// A run that started less than a sleep after the previous sample isn't drawn before that sample.
		const FSampleTiming Previous = MakeSample(10.0, 9.99);
		const FSampleGap Gap = ComputeGap(*this, TEXT("Run right after a sample"), &Previous, MakeSample(10.001, 10.0004));
		TestEqual(TEXT("Run right after a sample: next start"), Gap.NextStartTime, 10.0, Epsilon);
		TestTrue(TEXT("Run right after a sample: stacks shared"), Gap.bShareStack);
	}
	{
		// The first sample starts like one in a new run, but not before the trace: a run that started before it has a
		// negative time.
		const FSampleGap Long = ComputeGap(*this, TEXT("First sample, long native call"), nullptr, MakeSample(10.0, 9.98));
		TestEqual(TEXT("First sample, long native call: next start"), Long.NextStartTime, 9.98, Epsilon);

		const FSampleGap Short = ComputeGap(*this, TEXT("First sample, short run"), nullptr, MakeSample(10.0, 9.9998));
		TestEqual(TEXT("First sample, short run: next start"), Short.NextStartTime, 9.9989, Epsilon);

		const FSampleGap BeforeTrace = ComputeGap(*this, TEXT("First sample, run before the trace"), nullptr, MakeSample(0.01, -1.0));
		TestEqual(TEXT("First sample, run before the trace: next start"), BeforeTrace.NextStartTime, 0.0, Epsilon);
	}
	{
		// A sample nobody requested has no sleep: in a new run, it reaches back to the start of the run.
		const FSampleTiming Previous = MakeSample(10.0, 9.99);
		const FSampleGap Gap = ComputeGap(*this, TEXT("Unrequested sample"), &Previous, MakeSample(10.021, 10.02, 0.0));
		TestEqual(TEXT("Unrequested sample: next start"), Gap.NextStartTime, 10.02, Epsilon);
		TestFalse(TEXT("Unrequested sample: stacks not shared"), Gap.bShareStack);
	}
	{
		// Traces without RunningSince keep a 2 ms sample width and share stacks across up to 3 ms.
		const FSampleTiming Previous = MakeOldSample(10.0);
		const FSampleGap Close = ComputeGap(*this, TEXT("Old trace, close"), &Previous, MakeOldSample(10.001));
		TestEqual(TEXT("Old trace, close: previous end"), Close.PreviousEndTime, 10.0005, Epsilon);
		TestEqual(TEXT("Old trace, close: next start"), Close.NextStartTime, 10.0005, Epsilon);
		TestTrue(TEXT("Old trace, close: stacks shared"), Close.bShareStack);

		const FSampleGap Far = ComputeGap(*this, TEXT("Old trace, far"), &Previous, MakeOldSample(10.01));
		TestEqual(TEXT("Old trace, far: previous end"), Far.PreviousEndTime, 10.001, Epsilon);
		TestEqual(TEXT("Old trace, far: next start"), Far.NextStartTime, 10.009, Epsilon);
		TestFalse(TEXT("Old trace, far: stacks not shared"), Far.bShareStack);
	}
	{
		TestEqual(TEXT("Last sample: ends at its time"), FVerseAnalyzer::ComputeLastSampleEndTime(MakeSample(5.0, 4.0)), 5.0, Epsilon);
		TestEqual(TEXT("Last sample: old trace"), FVerseAnalyzer::ComputeLastSampleEndTime(MakeOldSample(5.0)), 5.001, Epsilon);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseSharedStackTest, GetTraceServicesUnitTestBaseName() + TEXT("Verse.SharedStack"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FVerseSharedStackTest::RunTest(const FString& Parameters)
{
	using namespace VerseTraceAnalysisTests;

	// Outermost frame first; the innermost frame of a native sample is the native function.
	const TArray<uint32> Native = {1, 2, 3};
	const TArray<uint32> OtherNative = {1, 2, 4};
	const TArray<uint32> Caller = {1, 2};
	const TArray<uint32> Empty;

	TestEqual(TEXT("Same stack"), FVerseAnalyzer::ComputeSharedStackSize(Native, Native), 3);
	TestEqual(TEXT("Another native function"), FVerseAnalyzer::ComputeSharedStackSize(Native, OtherNative), 2);
	TestEqual(TEXT("Back in the caller"), FVerseAnalyzer::ComputeSharedStackSize(Native, Caller), 2);
	TestEqual(TEXT("Deeper"), FVerseAnalyzer::ComputeSharedStackSize(Caller, Native), 2);
	TestEqual(TEXT("Empty previous stack"), FVerseAnalyzer::ComputeSharedStackSize(Empty, Native), 0);

	return true;
}

} // namespace UE::Insights::Automation
