// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateStreamDebugRenderer.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Entity/EntityComponentUtils.h"
#include "Misc/CString.h"
#include "StateStreamTypeId.h"

TAutoConsoleVariable<FString> CVarStateStreamDebugExpand(
	TEXT("r.StateStream.DebugExpand"),
	TEXT("*"),
	TEXT("Controls which entity streams show expanded component details in stat statestream.\n")
	TEXT("Empty = all collapsed, \"*\" = all expanded, \"Name1,Name2\" = expand the streams whose name contains any of them."),
	ECVF_Default
);

namespace UE::StateStream
{

bool IsStreamExpanded(const TCHAR* StreamName)
{
	const FString ExpandFilter = CVarStateStreamDebugExpand.GetValueOnGameThread();
	if (ExpandFilter == TEXT("*"))
	{
		return true;
	}

	TArray<FString> Tokens;
	ExpandFilter.ParseIntoArray(Tokens, TEXT(","), true);
	for (FString& Token : Tokens)
	{
		Token.TrimStartAndEndInline();
		if (!Token.IsEmpty() && FCString::Stristr(StreamName, *Token))
		{
			return true;
		}
	}
	return false;
}

FStateStreamDebugElements& IStateStreamDebugRenderer::GetDebugElements()
{
	static FStateStreamDebugElements Instance;
	return Instance;
}

FString IStateStreamDebugRenderer::FormatMemorySize(const uint64 Bytes)
{
	if (Bytes < 1024)
	{
		return FString::Printf(TEXT("%llu B"), Bytes);
	}
	if (Bytes < 1024 * 1024)
	{
		return FString::Printf(TEXT("%.1f KB"), double(Bytes) / 1024.0);
	}
	return FString::Printf(TEXT("%.1f MB"), double(Bytes) / (1024.0 * 1024.0));
}

FStateStreamTimings& IStateStreamDebugRenderer::GetDebugTimings()
{
	static FStateStreamTimings Instance;
	return Instance;
}

int32 IStateStreamDebugRenderer::GetMaxItemsPerGroup()
{
	static IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("stats.MaxPerGroup"));
	return CVar ? CVar->GetInt() : 25;
}

void FStateStreamTimings::CloseTimingWindow()
{
	// The stat hidden since its last draw gathered nothing meanwhile: the window restarts, its counts dropped, rather than
	// average them over the hidden frames
	if (GFrameCounter > LastDrawnFrame + ActiveFrameWindow)
	{
		for (uint32 TypeIndex = 0; TypeIndex < MaxTimedTypes; ++TypeIndex)
		{
			for (FTimingCounters* const Counters : {&ProducerCounters[TypeIndex], &ConsumerCounters[TypeIndex]})
			{
				for (std::atomic<uint64>& Cycles : Counters->StepCycles)
				{
					Cycles.store(0, std::memory_order_relaxed);
				}
				Counters->NumPasses.store(0, std::memory_order_relaxed);
			}
		}
		WindowStartFrame = GFrameCounter;
	}
	LastDrawnFrame = GFrameCounter;
	const uint64 NumFrames = GFrameCounter - WindowStartFrame;
	if (NumFrames < WindowFrames)
	{
		return;
	}
	WindowStartFrame = GFrameCounter;
	const double MillisecondsPerCycle = FPlatformTime::GetSecondsPerCycle64() * 1000.0;
	// A producer's cost is that of every tick of the game frame, a consumer's that of one of its frames
	const auto CloseCounters = [NumFrames, MillisecondsPerCycle](FTimingCounters& Counters, FTimingAverages& Averages, const int32 NumSteps, const bool bPerPass)
	{
		const uint32 NumPasses = Counters.NumPasses.exchange(0, std::memory_order_relaxed);
		const double NumAveraged = double(bPerPass ? FMath::Max<uint64>(NumPasses, 1) : NumFrames);
		uint64 TotalCycles = 0;
		for (int32 Step = 0; Step < NumSteps; ++Step)
		{
			const uint64 Cycles = Counters.StepCycles[Step].exchange(0, std::memory_order_relaxed);
			TotalCycles += Cycles;
			Averages.StepMilliseconds[Step] = double(Cycles) * MillisecondsPerCycle / NumAveraged;
		}
		Averages.PassesPerFrame = double(NumPasses) / double(NumFrames);
		Averages.bWasActive = TotalCycles != 0 || NumPasses != 0;
	};
	for (uint32 TypeIndex = 0; TypeIndex < MaxTimedTypes; ++TypeIndex)
	{
		CloseCounters(ProducerCounters[TypeIndex], ProducerAverages[TypeIndex], static_cast<int32>(EProducerTimingStep::Num), false);
		CloseCounters(ConsumerCounters[TypeIndex], ConsumerAverages[TypeIndex], static_cast<int32>(EConsumerTimingStep::Num), true);
	}
}

void FStateStreamTimings::DrawTimedRows(IStateStreamDebugRenderer& DebugRenderer, const TConstArrayView<FStringView> Columns, const TCHAR* Line,
	const FTimingAverages (&Averages)[MaxTimedTypes], const int32 NumSteps, const char* (*GetTypeName)(uint32))
{
	DebugRenderer.DrawHeader(Columns, FColor(255, 51, 0));
	DebugRenderer.DrawText(Line, FColor::Yellow);
	for (uint32 TypeId = 0; TypeId < MaxTimedTypes; ++TypeId)
	{
		const FTimingAverages& TypeAverages = Averages[TypeId];
		if (!TypeAverages.bWasActive)
		{
			continue;
		}
		const char* const TypeName = GetTypeName(TypeId);
		TArray<FString, TInlineAllocator<8>> Values;
		Values.Add(TypeName ? Private::ExtractTypeName(TypeName) : FString::Printf(TEXT("Type %u"), TypeId));
		Values.Add(FString::Printf(TEXT("%.1f"), TypeAverages.PassesPerFrame));
		double TotalMilliseconds = 0.0;
		for (int32 Step = 0; Step < NumSteps; ++Step)
		{
			Values.Add(FString::Printf(TEXT("%.3f"), TypeAverages.StepMilliseconds[Step]));
			TotalMilliseconds += TypeAverages.StepMilliseconds[Step];
		}
		Values.Add(FString::Printf(TEXT("%.3f"), TotalMilliseconds));
		DebugRenderer.DrawRowValues(Values, FColor::Green);
	}
}

void FStateStreamTimings::DrawDebugTimings(IStateStreamDebugRenderer& DebugRenderer)
{
	CloseTimingWindow();

	// A producer's ms sum the ticks of a game frame, a consumer's are those of one consumer frame. The step columns follow the
	// steps' order.
	TStringBuilder<160> ProducerLine;
	ProducerLine.Appendf(TEXT("- [Producers]  ms per game frame, all its ticks summed, averaged over %llu frames"), WindowFrames);
	const FStringView ProducerColumns[] = {
		FStringView(TEXT("Producer")), FStringView(TEXT("Ticks")), FStringView(TEXT("Open")), FStringView(TEXT("Close")),
		FStringView(TEXT("Write")), FStringView(TEXT("Total"))
	};
	static_assert(UE_ARRAY_COUNT(ProducerColumns) == static_cast<int32>(EProducerTimingStep::Num) + 3, "A column per producer step");
	DrawTimedRows(DebugRenderer, ProducerColumns, *ProducerLine, ProducerAverages, static_cast<int32>(EProducerTimingStep::Num), &Private::GetProducerTypeName);

	TStringBuilder<160> ConsumerLine;
	ConsumerLine.Appendf(TEXT("- [Consumers]  ms per consumer frame, averaged over its frames of the last %llu game frames"), WindowFrames);
	const FStringView ConsumerColumns[] = {
		FStringView(TEXT("Consumer")), FStringView(TEXT("Frames")), FStringView(TEXT("Apply")), FStringView(TEXT("Blend")),
		FStringView(TEXT("Query")), FStringView(TEXT("Total"))
	};
	static_assert(UE_ARRAY_COUNT(ConsumerColumns) == static_cast<int32>(EConsumerTimingStep::Num) + 3, "A column per consumer step");
	DrawTimedRows(DebugRenderer, ConsumerColumns, *ConsumerLine, ConsumerAverages, static_cast<int32>(EConsumerTimingStep::Num), &Private::GetConsumerTypeName);
}

void FStateStreamDebugElements::DrawDebugElements(const FString& DebugName, IStateStreamDebugRenderer& Renderer) const
{
	// Snapshot the data under lock, then render lock-free
	TMap<FString, uint32> Snapshot;
	{
		UE::TUniqueLock Lock(CountsLock);
		Snapshot = DebugElementsCounts;
	}

	const bool bExpanded = IsStreamExpanded(*DebugName);

	// Summary row
	TStringBuilder<256> SummaryLine;
	SummaryLine.Appendf(TEXT("%s [%s]  Types: %d"),
		bExpanded ? TEXT("-") : TEXT("+"),
		*DebugName,
		Snapshot.Num());

	if (!bExpanded)
	{
		Renderer.DrawText(*SummaryLine, FColor::Yellow);
		return;
	}

	// Column headers (no background) - 2 repeated (Command, Count) groups
	constexpr int32 Repetition = 2;
	const FStringView ColumnNames[] = {
		FStringView(TEXT("Command")), FStringView(TEXT("Count"))
	};
	Renderer.DrawHeader(ColumnNames, FColor(255, 51, 0), Repetition);
	Renderer.DrawText(*SummaryLine, FColor::Yellow);

	// Collect into an array for indexed access
	TArray<TPair<FString, uint32>> Items;
	Items.Reserve(Snapshot.Num());
	for (const TPair<FString, uint32>& Pair : Snapshot)
	{
		Items.Emplace(Pair.Key, Pair.Value);
	}

	// Pack Repetition command/count pairs per row (MaxPerGroup applies to rows, not individual items)
	const int32 MaxRows = IStateStreamDebugRenderer::GetMaxItemsPerGroup();
	int32 RowCount = 0;

	for (int32 ItemIndex = 0; ItemIndex < Items.Num(); ItemIndex += Repetition)
	{
		if (RowCount >= MaxRows)
		{
			Renderer.DrawMoreItemsMessage(Items.Num() - ItemIndex);
			break;
		}

		// Build flat values array: [Command0, Count0, Command1, Count1, Command2, Count2]
		TArray<FString, TInlineAllocator<8>> ValueStrings;
		const int32 NumInRow = FMath::Min(Repetition, Items.Num() - ItemIndex);
		for (int32 ColumnIndex = 0; ColumnIndex < NumInRow; ++ColumnIndex)
		{
			ValueStrings.Add(Items[ItemIndex + ColumnIndex].Key);
			ValueStrings.Add(FString::Printf(TEXT("%u"), Items[ItemIndex + ColumnIndex].Value));
		}
		Renderer.DrawRowValues(ValueStrings, FColor::Green, NumInRow);
		++RowCount;
	}
}

}
