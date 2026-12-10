// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnalysisServicePrivate.h"
#include "Analyzers/StatsTraceAnalysis.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Model/CountersPrivate.h"
#include "Model/FramesPrivate.h"
#include "ProfilingDebugging/MiscTrace.h"

// TraceAnalysis
#include "Trace/Analysis.h"
#include "Trace/Analyzer.h"
#include "Trace/DataStream.h"
#include "Trace/OutDataStream.h"
#include "Trace/TraceWriter.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Insights::Automation
{
FString GetTraceServicesUnitTestBaseName();
}

namespace TraceServices
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// Stats counters
//
// A thread keeps its Stats ops in a buffer and sends them in one Stats.EventBatch2 event when the buffer is full (see
// StatsTrace.cpp). The batches are analyzed in the order they were sent. So the ops of a batch can be older than the ops
// of the batches analyzed before it, and older than the game frames that have already begun. The values of a counter
// must only depend on the times of its ops, not on the order the batches arrive in.
//
// The tests below write a trace in memory with FTraceWriter (the events are analyzed in the order they are written),
// analyze it with FStatsAnalyzer and check the values of the counters.
////////////////////////////////////////////////////////////////////////////////////////////////////

namespace StatsCountersTestHelpers
{
	constexpr uint64 StartCycle = 1000 * 1000 * 1000;
	constexpr uint64 CycleFrequency = 1000 * 1000;
	constexpr double TimeTolerance = 1.0e-9;
	constexpr double InfiniteTime = std::numeric_limits<double>::infinity();

	static uint64 ToCycle(double Time)
	{
		return StartCycle + uint64(FMath::RoundToInt64(Time * double(CycleFrequency)));
	}

	// The ops that a thread sends in one Stats.EventBatch2 event, encoded as FStatsTraceInternal does (StatsTrace.cpp).
	// The ops of a batch are in time order. The first op has the cycle of its time, each of the others has the number
	// of cycles since the op before it.
	class FStatBatch
	{
	public:
		FStatBatch& Increment(uint32 StatId, double Time)
		{
			AddOp(StatId, OpType_Increment, Time);
			return *this;
		}

		FStatBatch& Decrement(uint32 StatId, double Time)
		{
			AddOp(StatId, OpType_Decrement, Time);
			return *this;
		}

		FStatBatch& Add(uint32 StatId, double Time, int64 Amount)
		{
			AddOp(StatId, OpType_AddInteger, Time);
			AddInteger(Amount);
			return *this;
		}

		FStatBatch& Set(uint32 StatId, double Time, int64 Value)
		{
			AddOp(StatId, OpType_SetInteger, Time);
			AddInteger(Value);
			return *this;
		}

		FStatBatch& AddFloat(uint32 StatId, double Time, double Amount)
		{
			AddOp(StatId, OpType_AddFloat, Time);
			Data.Append(reinterpret_cast<const uint8*>(&Amount), sizeof(double));
			return *this;
		}

		FStatBatch& SetFloat(uint32 StatId, double Time, double Value)
		{
			AddOp(StatId, OpType_SetFloat, Time);
			Data.Append(reinterpret_cast<const uint8*>(&Value), sizeof(double));
			return *this;
		}

		const TArray<uint8>& GetData() const
		{
			return Data;
		}

	private:
		enum EOpType : uint8
		{
			OpType_Increment = 0,
			OpType_Decrement = 1,
			OpType_AddInteger = 2,
			OpType_SetInteger = 3,
			OpType_AddFloat = 4,
			OpType_SetFloat = 5,
		};

		void AddOp(uint32 StatId, EOpType OpType, double Time)
		{
			const uint64 Cycle = ToCycle(Time);
			uint8 Buffer[20];
			uint8* BufferPtr = Buffer;
			FTraceUtils::Encode7bit((uint64(StatId) << 3) | uint64(OpType), BufferPtr);
			FTraceUtils::Encode7bit(Cycle - LastCycle, BufferPtr);
			LastCycle = Cycle;
			Data.Append(Buffer, int32(BufferPtr - Buffer));
		}

		void AddInteger(int64 Value)
		{
			uint8 Buffer[10];
			uint8* BufferPtr = Buffer;
			FTraceUtils::EncodeZigZag(Value, BufferPtr);
			Data.Append(Buffer, int32(BufferPtr - Buffer));
		}

		TArray<uint8> Data;
		uint64 LastCycle = 0;
	};

	class FMemoryOutDataStream : public UE::Trace::IOutDataStream
	{
	public:
		virtual int32 Write(void* InData, uint32 Size) override
		{
			Data.Append(static_cast<const uint8*>(InData), int32(Size));
			return int32(Size);
		}

		TArray<uint8> Data;
	};

	class FMemoryInDataStream : public UE::Trace::IInDataStream
	{
	public:
		explicit FMemoryInDataStream(TConstArrayView<uint8> InData)
			: Data(InData)
		{
		}

		virtual int32 Read(void* OutData, uint32 Size) override
		{
			const int32 ReadSize = FMath::Min(int32(Size), Data.Num() - Offset);
			FMemory::Memcpy(OutData, Data.GetData() + Offset, ReadSize);
			Offset += ReadSize;
			return ReadSize;
		}

	private:
		TConstArrayView<uint8> Data;
		int32 Offset = 0;
	};

	// Writes a trace with the Stats events and the BeginFrame events, declared as StatsTrace.cpp and MiscTrace.cpp
	// declare them.
	class FStatsTestTraceWriter
	{
	public:
		FStatsTestTraceWriter()
			: Writer(DataStream)
		{
			using namespace UE::Trace;

			Writer.SetCustomClock(CycleFrequency, []() { return StartCycle; }, StartCycle, 0.0);
			Writer.Begin();

			SpecEventId = Writer.DeclareEvent(ANSITEXTVIEW("Stats"), ANSITEXTVIEW("Spec"), ETraceWriterEventFlags::ImportantNoSync)
				.Field(ANSITEXTVIEW("Id"), ETraceWriterFieldType::Uint32)
				.Field(ANSITEXTVIEW("IsFloatingPoint"), ETraceWriterFieldType::Bool)
				.Field(ANSITEXTVIEW("IsMemory"), ETraceWriterFieldType::Bool)
				.Field(ANSITEXTVIEW("ShouldClearEveryFrame"), ETraceWriterFieldType::Bool)
				.Field(ANSITEXTVIEW("Name"), ETraceWriterFieldType::AnsiString)
				.Field(ANSITEXTVIEW("Description"), ETraceWriterFieldType::AnsiString)
				.Field(ANSITEXTVIEW("Group"), ETraceWriterFieldType::AnsiString)
				.End();

			BatchEventId = Writer.DeclareEvent(ANSITEXTVIEW("Stats"), ANSITEXTVIEW("EventBatch2"))
				.Field(ANSITEXTVIEW("Data"), ETraceWriterFieldType::ArrayFlag | ETraceWriterFieldType::Uint8)
				.End();

			BeginFrameEventId = Writer.DeclareEvent(ANSITEXTVIEW("Misc"), ANSITEXTVIEW("BeginFrame"))
				.Field(ANSITEXTVIEW("Cycle"), ETraceWriterFieldType::Uint64)
				.Field(ANSITEXTVIEW("FrameType"), ETraceWriterFieldType::Uint8)
				.End();

			GameThreadId = Writer.RegisterThread("GameThread");
		}

		uint32 RegisterThread(const ANSICHAR* ThreadName)
		{
			return Writer.RegisterThread(ThreadName);
		}

		void Spec(uint32 StatId, const ANSICHAR* Name, bool bShouldClearEveryFrame, bool bIsFloatingPoint = false)
		{
			Writer.SetCurrentThreadImportants();
			Writer.WriteEvent(SpecEventId)
				.Field(0, StatId)
				.Field(1, bIsFloatingPoint)
				.Field(2, false) // IsMemory
				.Field(3, bShouldClearEveryFrame)
				.Field(4, FAnsiStringView(Name))
				.Field(5, ANSITEXTVIEW("A stat of the Stats counters tests"))
				.Field(6, ANSITEXTVIEW("StatsCountersTests"))
				.End();
		}

		void Batch(uint32 ThreadId, const FStatBatch& StatBatch)
		{
			Writer.SetCurrentThread(ThreadId);
			Writer.WriteEvent(BatchEventId)
				.Field(0, static_cast<const void*>(StatBatch.GetData().GetData()), uint32(StatBatch.GetData().Num()))
				.End();
		}

		void BeginFrame(double Time, ETraceFrameType FrameType = TraceFrameType_Game)
		{
			Writer.SetCurrentThread(GameThreadId);
			Writer.WriteEvent(BeginFrameEventId)
				.Field(0, ToCycle(Time))
				.Field(1, uint8(FrameType))
				.End();
		}

		bool End(FAutomationTestBase& Test)
		{
			Writer.End();

			bool bSuccess = true;
			for (FString Error = Writer.GetLastError(); !Error.IsEmpty(); Error = Writer.GetLastError())
			{
				Test.AddError(FString::Printf(TEXT("FTraceWriter error: %s"), *Error));
				bSuccess = false;
			}
			return bSuccess;
		}

		TConstArrayView<uint8> GetData() const
		{
			return DataStream.Data;
		}

	private:
		FMemoryOutDataStream DataStream;
		UE::Trace::FTraceWriter Writer;
		uint32 SpecEventId = 0;
		uint32 BatchEventId = 0;
		uint32 BeginFrameEventId = 0;
		uint32 GameThreadId = 0;
	};

	// Adds the frames to the frame provider, as FMiscTraceAnalyzer does.
	class FFrameTestAnalyzer : public UE::Trace::IAnalyzer
	{
	public:
		FFrameTestAnalyzer(IAnalysisSession& InSession, FFrameProvider& InFrameProvider)
			: Session(InSession)
			, FrameProvider(InFrameProvider)
		{
		}

		virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override
		{
			Context.InterfaceBuilder.RouteEvent(0, "Misc", "BeginFrame");
		}

		virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override
		{
			FAnalysisSessionEditScope EditScope(Session);

			const uint64 Cycle = Context.EventData.GetValue<uint64>("Cycle");
			const uint8 FrameType = Context.EventData.GetValue<uint8>("FrameType");
			FrameProvider.BeginFrame(ETraceFrameType(FrameType), Context.EventTime.AsSeconds(Cycle));
			return true;
		}

	private:
		IAnalysisSession& Session;
		FFrameProvider& FrameProvider;
	};

	// An analysis session with a frame provider and a counter provider, for the analysis of a trace with FStatsAnalyzer.
	class FStatsTestAnalysis
	{
	public:
		FStatsTestAnalysis()
			: Session(0, TEXT("StatsCountersTest"), TUniquePtr<UE::Trace::IInDataStream>())
		{
			FAnalysisSessionEditScope EditScope(Session);

			FrameProvider = MakeShared<FFrameProvider>(Session);
			Session.AddProvider(GetFrameProviderName(), FrameProvider);

			CounterProvider = MakeShared<FCounterProvider>(Session, *FrameProvider);
			Session.AddProvider(GetCounterProviderName(), CounterProvider, CounterProvider);
		}

		void Analyze(TConstArrayView<uint8> TraceData)
		{
			FMemoryInDataStream DataStream(TraceData);
			FFrameTestAnalyzer FrameAnalyzer(Session, *FrameProvider);
			FStatsAnalyzer StatsAnalyzer(Session, *CounterProvider);

			UE::Trace::FAnalysisContext Context;
			Context.AddAnalyzer(FrameAnalyzer);
			Context.AddAnalyzer(StatsAnalyzer);
			Context.Process(DataStream).Wait();
		}

		const ICounter* FindCounter(const TCHAR* Name) const
		{
			const ICounter* FoundCounter = nullptr;
			CounterProvider->EnumerateCounters([Name, &FoundCounter](uint32 CounterId, const ICounter& Counter)
				{
					if (Counter.GetName() && FCString::Strcmp(Counter.GetName(), Name) == 0)
					{
						FoundCounter = &Counter;
					}
				});
			return FoundCounter;
		}

		FAnalysisSession Session;

	private:
		TSharedPtr<FFrameProvider> FrameProvider;
		TSharedPtr<FCounterProvider> CounterProvider;
	};

	// The value of a counter after an op, or the op itself (the op type and its argument).
	struct FCounterSample
	{
		double Time = 0.0;
		double Value = 0.0;
		ECounterOpType OpType = ECounterOpType::Set;
	};

	static TArray<FCounterSample> ReadValues(const ICounter& Counter, double StartTime = -InfiniteTime, double EndTime = InfiniteTime, bool bIncludeExternalBounds = false)
	{
		TArray<FCounterSample> Samples;
		if (Counter.IsFloatingPoint())
		{
			Counter.EnumerateFloatValues(StartTime, EndTime, bIncludeExternalBounds, [&Samples](double Time, double Value)
				{
					Samples.Add({ Time, Value });
				});
		}
		else
		{
			Counter.EnumerateValues(StartTime, EndTime, bIncludeExternalBounds, [&Samples](double Time, int64 Value)
				{
					Samples.Add({ Time, double(Value) });
				});
		}
		return Samples;
	}

	static TArray<FCounterSample> ReadOps(const ICounter& Counter)
	{
		TArray<FCounterSample> Samples;
		Counter.EnumerateOps(-InfiniteTime, InfiniteTime, false, [&Samples](double Time, ECounterOpType OpType, int64 Argument)
			{
				Samples.Add({ Time, double(Argument), OpType });
			});
		return Samples;
	}

	static FString SamplesToString(const TArray<FCounterSample>& Samples, bool bAreOps)
	{
		constexpr int32 MaxNumSamples = 16;

		FString String;
		for (int32 Index = 0; Index < Samples.Num() && Index < MaxNumSamples; ++Index)
		{
			const FCounterSample& Sample = Samples[Index];
			const TCHAR* OpName = !bAreOps ? TEXT("") : (Sample.OpType == ECounterOpType::Set) ? TEXT(" Set") : TEXT(" Add");
			String += FString::Printf(TEXT("%s(%f%s %f)"), Index > 0 ? TEXT(", ") : TEXT(""), Sample.Time, OpName, Sample.Value);
		}
		if (Samples.Num() > MaxNumSamples)
		{
			String += TEXT(", ...");
		}
		return String;
	}

	// Checks the times and the values of the samples (for ops: the times, the op types and the arguments).
	static void TestSamples(FAutomationTestBase& Test, const TCHAR* What, const TArray<FCounterSample>& Samples, const TArray<FCounterSample>& ExpectedSamples, bool bAreOps = false)
	{
		const int32 NumCommonSamples = FMath::Min(Samples.Num(), ExpectedSamples.Num());
		int32 FirstDifferentIndex = 0;
		while (FirstDifferentIndex < NumCommonSamples
			&& FMath::IsNearlyEqual(Samples[FirstDifferentIndex].Time, ExpectedSamples[FirstDifferentIndex].Time, TimeTolerance)
			&& Samples[FirstDifferentIndex].Value == ExpectedSamples[FirstDifferentIndex].Value
			&& Samples[FirstDifferentIndex].OpType == ExpectedSamples[FirstDifferentIndex].OpType)
		{
			++FirstDifferentIndex;
		}
		if (FirstDifferentIndex < NumCommonSamples || Samples.Num() != ExpectedSamples.Num())
		{
			Test.AddError(FString::Printf(TEXT("%s: got %d samples [%s], expected %d samples [%s]; the first difference is at index %d."), What,
				Samples.Num(), *SamplesToString(Samples, bAreOps), ExpectedSamples.Num(), *SamplesToString(ExpectedSamples, bAreOps), FirstDifferentIndex));
		}
	}

	static void TestCounterValues(FAutomationTestBase& Test, const FStatsTestAnalysis& Analysis, const TCHAR* CounterName, const TArray<FCounterSample>& ExpectedValues)
	{
		const ICounter* Counter = Analysis.FindCounter(CounterName);
		if (Test.TestNotNull(*FString::Printf(TEXT("Counter \"%s\""), CounterName), Counter))
		{
			TestSamples(Test, *FString::Printf(TEXT("Values of \"%s\""), CounterName), ReadValues(*Counter), ExpectedValues);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Ops with the same time
//
// The clock of some platforms counts microseconds (ex. Android), so a thread often makes several ops of a stat at the same
// time. Ops with the same time must keep the order they arrive in, which for the ops of one thread is the order they
// were made in. This also holds for a batch that arrives after later ops of the stat.
////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStatsOpsWithSameTimeTest, UE::Insights::Automation::GetTraceServicesUnitTestBaseName() + TEXT("Stats.OpsWithSameTime"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FStatsOpsWithSameTimeTest::RunTest(const FString& Parameters)
{
	using namespace StatsCountersTestHelpers;

	constexpr uint32 LateBatchesStatId = 1;
	constexpr uint32 ManyOpsStatId = 2;

	// More ops than a page of the counter holds (1024).
	constexpr int32 NumOpsWithSameTime = 1500;
	constexpr int32 NumOpsPerBatch = 100;

	FStatsTestTraceWriter Trace;
	const uint32 Thread1 = Trace.RegisterThread("Worker 1");
	const uint32 Thread2 = Trace.RegisterThread("Worker 2");
	const uint32 Thread3 = Trace.RegisterThread("Worker 3");
	const uint32 Thread4 = Trace.RegisterThread("Worker 4");
	const uint32 Thread5 = Trace.RegisterThread("Worker 5");

	Trace.Spec(LateBatchesStatId, "StatsTest.LateBatches", false);
	Trace.Spec(ManyOpsStatId, "StatsTest.ManyOps", false);

	// Each of the batches below has two ops of the stat with the same time, and arrives after later ops of the stat.
	Trace.Batch(Thread1, FStatBatch().Set(LateBatchesStatId, 1.0, 10).Set(LateBatchesStatId, 3.0, 100));
	Trace.Batch(Thread2, FStatBatch().Set(LateBatchesStatId, 2.0, 20).Add(LateBatchesStatId, 2.0, 5)); // between the ops of the stat
	Trace.Batch(Thread3, FStatBatch().Set(LateBatchesStatId, 0.5, 1).Add(LateBatchesStatId, 0.5, 2)); // before the first op of the stat
	Trace.Batch(Thread4, FStatBatch().Add(LateBatchesStatId, 0.5, 4).Add(LateBatchesStatId, 1.0, 7)); // at the times of ops of other batches

	// Many ops with the same time (they are on more than one page of the counter), then a later op.
	for (int32 OpIndex = 0; OpIndex < NumOpsWithSameTime; OpIndex += NumOpsPerBatch)
	{
		FStatBatch StatBatch;
		for (int32 Index = OpIndex; Index < OpIndex + NumOpsPerBatch; ++Index)
		{
			StatBatch.Set(ManyOpsStatId, 5.0, Index);
		}
		Trace.Batch(Thread1, StatBatch);
	}
	Trace.Batch(Thread1, FStatBatch().Set(ManyOpsStatId, 6.0, 5000));
	// An op with the same time as the many ops, that arrives after the later op: it goes after all of them.
	Trace.Batch(Thread5, FStatBatch().Set(ManyOpsStatId, 5.0, 9999));

	if (!Trace.End(*this))
	{
		return false;
	}

	FStatsTestAnalysis Analysis;
	Analysis.Analyze(Trace.GetData());

	FAnalysisSessionReadScope ReadScope(Analysis.Session);

	TestCounterValues(*this, Analysis, TEXT("StatsTest.LateBatches"),
		{
			{ 0.5, 1.0 }, { 0.5, 3.0 }, { 0.5, 7.0 },
			{ 1.0, 10.0 }, { 1.0, 17.0 },
			{ 2.0, 20.0 }, { 2.0, 25.0 },
			{ 3.0, 100.0 },
		});

	TArray<FCounterSample> ExpectedManyOpsValues;
	for (int32 Index = 0; Index < NumOpsWithSameTime; ++Index)
	{
		ExpectedManyOpsValues.Add({ 5.0, double(Index) });
	}
	ExpectedManyOpsValues.Add({ 5.0, 9999.0 });
	ExpectedManyOpsValues.Add({ 6.0, 5000.0 });
	TestCounterValues(*this, Analysis, TEXT("StatsTest.ManyOps"), ExpectedManyOpsValues);

	return !HasAnyErrors();
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// An op at the start time of a game frame
//
// The value of a stat that the runtime clears every frame goes back to 0 at the start of each game frame. An op at the
// start time of a frame is in the frame before it. This must not depend on whether the batch of the op arrives before or
// after the BeginFrame event of the frame, nor on the later ops and frames that arrived before the batch.
////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStatsOpAtFrameStartTest, UE::Insights::Automation::GetTraceServicesUnitTestBaseName() + TEXT("Stats.OpAtFrameStart"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FStatsOpAtFrameStartTest::RunTest(const FString& Parameters)
{
	using namespace StatsCountersTestHelpers;

	constexpr uint32 BatchAfterBeginFrameStatId = 1;
	constexpr uint32 BatchBeforeBeginFrameStatId = 2;
	constexpr uint32 LateBatchStatId = 3;

	FStatsTestTraceWriter Trace;
	const uint32 Thread1 = Trace.RegisterThread("Worker 1");
	const uint32 Thread2 = Trace.RegisterThread("Worker 2");
	const uint32 Thread3 = Trace.RegisterThread("Worker 3");
	const uint32 Thread4 = Trace.RegisterThread("Worker 4");

	Trace.Spec(BatchAfterBeginFrameStatId, "StatsTest.BatchAfterBeginFrame", true);
	Trace.Spec(BatchBeforeBeginFrameStatId, "StatsTest.BatchBeforeBeginFrame", true);
	Trace.Spec(LateBatchStatId, "StatsTest.LateBatch", true);

	// The three stats have the same ops in the frames that start at 1.0 and 2.0, but the op at 2.0 (the start time of
	// the second frame) arrives at a different point for each of them.
	Trace.BeginFrame(1.0);
	Trace.Batch(Thread1, FStatBatch().Add(BatchAfterBeginFrameStatId, 1.5, 5).Add(BatchBeforeBeginFrameStatId, 1.5, 5).Add(LateBatchStatId, 1.5, 5));
	Trace.Batch(Thread2, FStatBatch().Add(BatchBeforeBeginFrameStatId, 2.0, 3)); // before the BeginFrame event
	Trace.BeginFrame(2.0);
	Trace.Batch(Thread3, FStatBatch().Add(BatchAfterBeginFrameStatId, 2.0, 3)); // after the BeginFrame event
	Trace.Batch(Thread1, FStatBatch().Add(BatchAfterBeginFrameStatId, 2.5, 4).Add(BatchBeforeBeginFrameStatId, 2.5, 4).Add(LateBatchStatId, 2.5, 4));
	Trace.BeginFrame(3.0);
	Trace.Batch(Thread4, FStatBatch().Add(LateBatchStatId, 1.2, 2).Add(LateBatchStatId, 2.0, 3)); // after a later op and a later frame

	if (!Trace.End(*this))
	{
		return false;
	}

	FStatsTestAnalysis Analysis;
	Analysis.Analyze(Trace.GetData());

	FAnalysisSessionReadScope ReadScope(Analysis.Session);

	// The op at 2.0 counts in the first frame (5 + 3), then the value goes back to 0 at 2.0.
	const TArray<FCounterSample> ExpectedValues = { { 1.5, 5.0 }, { 2.0, 8.0 }, { 2.0, 0.0 }, { 2.5, 4.0 }, { 3.0, 0.0 } };
	TestCounterValues(*this, Analysis, TEXT("StatsTest.BatchAfterBeginFrame"), ExpectedValues);
	TestCounterValues(*this, Analysis, TEXT("StatsTest.BatchBeforeBeginFrame"), ExpectedValues);
	TestCounterValues(*this, Analysis, TEXT("StatsTest.LateBatch"), { { 1.2, 2.0 }, { 1.5, 7.0 }, { 2.0, 10.0 }, { 2.0, 0.0 }, { 2.5, 4.0 }, { 3.0, 0.0 } });

	// The "(1/frame)" counters have the last value of each frame.
	const TArray<FCounterSample> ExpectedFrameValues = { { 1.5, 0.0 }, { 2.0, 8.0 }, { 2.5, 4.0 } };
	TestCounterValues(*this, Analysis, TEXT("StatsTest.BatchAfterBeginFrame (1/frame)"), ExpectedFrameValues);
	TestCounterValues(*this, Analysis, TEXT("StatsTest.BatchBeforeBeginFrame (1/frame)"), ExpectedFrameValues);
	TestCounterValues(*this, Analysis, TEXT("StatsTest.LateBatch (1/frame)"), { { 1.2, 0.0 }, { 2.0, 10.0 }, { 2.5, 4.0 } });

	// A reset is enumerated as any other value of an interval.
	if (const ICounter* Counter = Analysis.FindCounter(TEXT("StatsTest.BatchAfterBeginFrame")))
	{
		TestSamples(*this, TEXT("Values in [1.9, 2.1]"), ReadValues(*Counter, 1.9, 2.1, false), { { 2.0, 8.0 }, { 2.0, 0.0 } });
		TestSamples(*this, TEXT("Values in [1.9, 2.1] and around it"), ReadValues(*Counter, 1.9, 2.1, true), { { 1.5, 5.0 }, { 2.0, 8.0 }, { 2.0, 0.0 }, { 2.5, 4.0 } });
	}

	return !HasAnyErrors();
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Frame resets
//
// A stat that the runtime clears every frame has a reset (a value of 0) at the start of each game frame that starts
// after its first op, also in the frames it has no op in. The resets are not ops of the trace and the analysis does not
// add them to the counter: a stat without ops has no values.
////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStatsFrameResetsTest, UE::Insights::Automation::GetTraceServicesUnitTestBaseName() + TEXT("Stats.FrameResets"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FStatsFrameResetsTest::RunTest(const FString& Parameters)
{
	using namespace StatsCountersTestHelpers;

	constexpr uint32 FloatStatId = 1;
	constexpr uint32 NoOpsStatId = 2;
	constexpr uint32 NotClearedStatId = 3;
	constexpr uint32 BackToZeroStatId = 4;

	FStatsTestTraceWriter Trace;
	const uint32 Thread1 = Trace.RegisterThread("Worker 1");

	Trace.Spec(FloatStatId, "StatsTest.Float", true, true);
	Trace.Spec(NoOpsStatId, "StatsTest.NoOps", true);
	Trace.Spec(NotClearedStatId, "StatsTest.NotCleared", false);
	Trace.Spec(BackToZeroStatId, "StatsTest.BackToZero", true);

	Trace.BeginFrame(1.0); // a frame before the first op of the stats
	Trace.Batch(Thread1, FStatBatch()
		.Increment(BackToZeroStatId, 1.2)
		.Decrement(BackToZeroStatId, 1.3) // the value is 0 again before the next frame starts
		.SetFloat(FloatStatId, 1.5, 1.5)
		.Add(NotClearedStatId, 1.5, 1));
	Trace.BeginFrame(2.0);
	Trace.Batch(Thread1, FStatBatch()
		.Increment(BackToZeroStatId, 2.5)
		.Add(NotClearedStatId, 2.5, 1));
	Trace.BeginFrame(3.0); // a frame without ops
	Trace.BeginFrame(4.0);
	Trace.Batch(Thread1, FStatBatch().AddFloat(FloatStatId, 4.5, 0.25));
	Trace.BeginFrame(4.7, TraceFrameType_Rendering); // only the game frames reset the stats
	Trace.Batch(Thread1, FStatBatch().AddFloat(FloatStatId, 4.8, 0.5));
	Trace.BeginFrame(5.0); // a frame after the last op of the stats

	if (!Trace.End(*this))
	{
		return false;
	}

	FStatsTestAnalysis Analysis;
	Analysis.Analyze(Trace.GetData());

	FAnalysisSessionReadScope ReadScope(Analysis.Session);

	// A reset at the start of each game frame after the first op: 2.0, 3.0, 4.0 and 5.0.
	TestCounterValues(*this, Analysis, TEXT("StatsTest.Float"), { { 1.5, 1.5 }, { 2.0, 0.0 }, { 3.0, 0.0 }, { 4.0, 0.0 }, { 4.5, 0.25 }, { 4.8, 0.75 }, { 5.0, 0.0 } });
	TestCounterValues(*this, Analysis, TEXT("StatsTest.BackToZero"), { { 1.2, 1.0 }, { 1.3, 0.0 }, { 2.0, 0.0 }, { 2.5, 1.0 }, { 3.0, 0.0 }, { 4.0, 0.0 }, { 5.0, 0.0 } });
	TestCounterValues(*this, Analysis, TEXT("StatsTest.NoOps"), {});
	TestCounterValues(*this, Analysis, TEXT("StatsTest.NotCleared"), { { 1.5, 1.0 }, { 2.5, 2.0 } });

	// A reset is a Set of 0, and the first op of a frame is a Set of its argument.
	if (const ICounter* Counter = Analysis.FindCounter(TEXT("StatsTest.BackToZero")))
	{
		TestSamples(*this, TEXT("Ops of \"StatsTest.BackToZero\""), ReadOps(*Counter),
			{
				{ 1.2, 1.0, ECounterOpType::Set },
				{ 1.3, -1.0, ECounterOpType::Add },
				{ 2.0, 0.0, ECounterOpType::Set },
				{ 2.5, 1.0, ECounterOpType::Set },
				{ 3.0, 0.0, ECounterOpType::Set },
				{ 4.0, 0.0, ECounterOpType::Set },
				{ 5.0, 0.0, ECounterOpType::Set },
			}, true);
	}

	return !HasAnyErrors();
}

} // namespace TraceServices

#endif // WITH_DEV_AUTOMATION_TESTS
