// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlueprintGraphFormatterApi.h"

#include "ActiveGraphResolver.h"
#include "BlueprintGraphFormatterLog.h"
#include "BlueprintGraphFormatterSettings.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Framework/Application/SlateApplication.h"
#include "GraphEditor.h"
#include "GraphFormatPress.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace
{
	FGraphFormatReport MakeReport(EGraphFormatOutcome Outcome, const TCHAR* Reason = TEXT(""))
	{
		FGraphFormatReport Report;
		Report.Outcome = Outcome;
		Report.Reason = Reason;
		return Report;
	}
}

FGraphFormatReport FBlueprintGraphFormatterApi::FormatGraph(UEdGraph* Graph)
{
	return FormatGraph(Graph, TSet<UEdGraphNode*>());
}

FGraphFormatReport FBlueprintGraphFormatterApi::FormatGraph(UEdGraph* Graph, const TSet<UEdGraphNode*>& Selection)
{
	// Every outcome writes one log line, so a run that did nothing still leaves evidence of why.
	const auto Skip = [Graph](const TCHAR* Reason)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Log, "Headless format: '%ls' skipped, %ls.", Graph ? *Graph->GetName() : TEXT("null"), Reason);
		return MakeReport(EGraphFormatOutcome::Skipped, Reason);
	};
	if (!Graph)
	{
		return Skip(TEXT("graph is null"));
	}
	if (!Graph->GetSchema() || !Graph->GetSchema()->IsA<UEdGraphSchema_K2>())
	{
		return Skip(TEXT("not a Blueprint graph"));
	}
	if (FBlueprintEditorUtils::IsGraphReadOnly(Graph))
	{
		return Skip(TEXT("graph is read-only"));
	}
	if (Graph->Nodes.IsEmpty())
	{
		return Skip(TEXT("graph is empty"));
	}

	FActiveGraphContext Context;
	Context.Graph = Graph;
	Context.Selection = Selection;
	if (FSlateApplication::IsInitialized())
	{
		Context.GraphEditor = SGraphEditor::FindGraphEditorForGraph(Graph);
		Context.Panel = Context.GraphEditor.IsValid() ? Context.GraphEditor->GetGraphPanel() : nullptr;
	}

	// The same pipeline as the Format Graph key, so an agent gets the graph a person would, reroutes included.
	const double StartTime = FPlatformTime::Seconds();
	const FGraphFormatPressResult Press = FGraphFormatPress::Run(Context, FFormatParams::FromSettings(*GetDefault<UBlueprintGraphFormatterSettings>()));
	const FLayoutResult& Result = Press.Layout;
	const double ElapsedMs = (FPlatformTime::Seconds() - StartTime) * 1000.0;
	for (const FString& Note : Result.Notes)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "  %ls", *Note);
	}
	if (Press.NumEstimated > 0)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "Headless format: graph '%ls': %d node(s) used estimated sizes or pin positions. Wires on those nodes may not be perfectly straight.", *Graph->GetName(), Press.NumEstimated);
	}
	// With a selection the layout drops every block that has no selected node, so an empty result can mean either
	// "already formatted" or "the selection sat in no block" (a lone comment box, a node off the execution path).
	if (Press.Snapshot.bSelectionScope && Result.NumBlocks == 0)
	{
		return Skip(TEXT("no execution block contains the selected nodes"));
	}
	if (Result.IsEmpty())
	{
		UE_LOGF(LogBlueprintGraphFormatter, Log, "Headless format: '%ls' %d block(s) checked, already formatted, nothing changed (%.1f ms).",
			*Graph->GetName(), Result.NumBlocks, ElapsedMs);
		return MakeReport(EGraphFormatOutcome::AlreadyFormatted);
	}
	if (Press.NumChanged == 0)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "Headless format: graph '%ls' computed a layout but nothing could be applied.", *Graph->GetName());
		return MakeReport(EGraphFormatOutcome::Failed, TEXT("layout could not be applied"));
	}
	UE_LOGF(LogBlueprintGraphFormatter, Log, "Headless format: '%ls' %d block(s), %d node position(s), %d comment box(es), %d bubble(s), %d wire(s) rerouted, %d reroute(s) removed, %d Get(s) added in %.1f ms.",
		*Graph->GetName(), Result.NumBlocks, Result.NewPositions.Num(), Result.NewCommentBounds.Num(), Result.CommentsToShowBubble.Num(),
		Result.NewReroutes.Num(), Result.KnotsToRemove.Num(), Result.NumAppliedGetters(), ElapsedMs);

	if (UBlueprint* Blueprint = FBlueprintEditorUtils::FindBlueprintForGraph(Graph))
	{
		Blueprint->MarkPackageDirty();
	}
	return MakeReport(EGraphFormatOutcome::Formatted);
}
