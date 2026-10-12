// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateStreamDebugRenderer.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/CString.h"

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

int32 IStateStreamDebugRenderer::GetMaxItemsPerGroup()
{
	static IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("stats.MaxPerGroup"));
	return CVar ? CVar->GetInt() : 25;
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

		TArray<FStringView, TInlineAllocator<8>> ValueViews;
		for (const FString& S : ValueStrings)
		{
			ValueViews.Add(S);
		}

		Renderer.DrawRow(ValueViews, FColor::Green, FColor::Green, NumInRow);
		++RowCount;
	}
}

}
