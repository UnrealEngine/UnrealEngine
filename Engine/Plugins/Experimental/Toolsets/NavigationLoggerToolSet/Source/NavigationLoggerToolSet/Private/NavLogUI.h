// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NavLogTypes.h"   // ENavLogEventType, FNavLogTimelineEntry

namespace NavLogUI
{
	// Row/glyph color per event type (distinct, readable in the editor dark theme).
	FLinearColor EventTypeColor(ENavLogEventType T);

	// One-line summary used as the row tooltip: "seq · Type · cause/dir · key · from -> to [intent]".
	FString FormatEntryLine(const FNavLogTimelineEntry& E);

	// Stable in-place sort by Column (one of: Seq, Time, Type, User), ascending or descending.
	// Unknown column leaves order unchanged.
	void SortEntries(TArray<TSharedPtr<FNavLogTimelineEntry>>& InOut, FName Column, bool bAscending);

	// Human-readable one-line summary of a widget reference.
	// Both empty -> "(none)"; DebugName empty -> ClassName; ClassName empty -> "[DebugName]";
	// else "ClassName [DebugName]".
	FString WidgetRefSummary(const FString& ClassName, const FString& DebugName);
	FString WidgetRefSummary(const FNavLogWidgetRef& Ref);

	// One WidgetRefSummary per line, root->leaf as stored. Empty -> "(no path)".
	FString FormatWidgetPath(const TArray<FNavLogWidgetRef>& Path);

	// Callstack frames joined by newlines. Empty -> "(no callstack captured)".
	FString FormatCallstack(const TArray<FString>& Callstack);
}
