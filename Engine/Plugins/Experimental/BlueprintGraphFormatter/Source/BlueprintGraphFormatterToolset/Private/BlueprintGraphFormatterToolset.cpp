// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlueprintGraphFormatterToolset.h"

#include "BlueprintGraphFormatterApi.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Engine/Blueprint.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogBlueprintGraphFormatterToolset, Log, All);

namespace
{
	void CollectGraphWithSubGraphs(UEdGraph* Graph, TArray<UEdGraph*>& OutGraphs)
	{
		if (!Graph)
		{
			return;
		}
		OutGraphs.Add(Graph);
		for (UEdGraph* SubGraph : Graph->SubGraphs)
		{
			CollectGraphWithSubGraphs(SubGraph, OutGraphs);
		}
	}

	TArray<UEdGraph*> CollectFormattableGraphs(const UBlueprint* Blueprint)
	{
		TArray<UEdGraph*> Graphs;
		for (UEdGraph* Graph : Blueprint->UbergraphPages)
		{
			CollectGraphWithSubGraphs(Graph, Graphs);
		}
		for (UEdGraph* Graph : Blueprint->FunctionGraphs)
		{
			CollectGraphWithSubGraphs(Graph, Graphs);
		}
		for (UEdGraph* Graph : Blueprint->MacroGraphs)
		{
			CollectGraphWithSubGraphs(Graph, Graphs);
		}
		return Graphs;
	}

	void FormatInto(UEdGraph* Graph, FBlueprintGraphFormatSummary& InOutSummary, const TSet<UEdGraphNode*>& Selection = TSet<UEdGraphNode*>())
	{
		const FGraphFormatReport Report = FBlueprintGraphFormatterApi::FormatGraph(Graph, Selection);
		switch (Report.Outcome)
		{
		case EGraphFormatOutcome::Formatted:
			++InOutSummary.Formatted;
			break;
		case EGraphFormatOutcome::AlreadyFormatted:
			++InOutSummary.AlreadyFormatted;
			break;
		case EGraphFormatOutcome::Skipped:
			++InOutSummary.Skipped;
			InOutSummary.Problems.Add(FString::Printf(TEXT("Skipped graph \"%s\": %s"), *Graph->GetName(), *Report.Reason));
			break;
		case EGraphFormatOutcome::Failed:
			++InOutSummary.Failed;
			InOutSummary.Problems.Add(FString::Printf(TEXT("Failed graph \"%s\": %s"), *Graph->GetName(), *Report.Reason));
			break;
		}
	}

	/** The named graph, or null after raising a script error that lists the graphs the Blueprint does have. */
	UEdGraph* FindGraphOrRaise(UBlueprint* Blueprint, const FString& GraphName)
	{
		if (!Blueprint)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
			return nullptr;
		}

		TArray<FString> KnownNames;
		for (UEdGraph* Graph : CollectFormattableGraphs(Blueprint))
		{
			if (Graph->GetName().Equals(GraphName, ESearchCase::IgnoreCase))
			{
				return Graph;
			}
			KnownNames.Add(Graph->GetName());
		}

		// The call fails for the agent, and the log keeps one line per call like every formatted graph gets.
		const FString Message = FString::Printf(TEXT("Blueprint %s has no event, function, or macro graph named \"%s\". Graphs: %s"),
			*Blueprint->GetName(), *GraphName, *FString::Join(KnownNames, TEXT(", ")));
		UE_LOGF(LogBlueprintGraphFormatterToolset, Warning, "Graph '%ls' skipped, %ls", *GraphName, *Message);
		UKismetSystemLibrary::RaiseScriptError(Message);
		return nullptr;
	}
}

FBlueprintGraphFormatSummary UBlueprintGraphFormatterToolset::FormatGraph(UBlueprint* Blueprint, const FString& GraphName)
{
	FBlueprintGraphFormatSummary Summary;
	if (UEdGraph* Graph = FindGraphOrRaise(Blueprint, GraphName))
	{
		FormatInto(Graph, Summary);
	}
	return Summary;
}

FBlueprintGraphFormatSummary UBlueprintGraphFormatterToolset::FormatNodes(UBlueprint* Blueprint, const FString& GraphName, const TArray<UEdGraphNode*>& Nodes)
{
	FBlueprintGraphFormatSummary Summary;
	UEdGraph* Graph = FindGraphOrRaise(Blueprint, GraphName);
	if (!Graph)
	{
		return Summary;
	}
	if (Nodes.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Nodes must not be empty. Pass the nodes to format, or call FormatGraph for the whole graph."));
		return Summary;
	}

	// A node from another graph would silently select nothing, so refuse it instead and name it.
	TSet<UEdGraphNode*> Selection;
	for (UEdGraphNode* Node : Nodes)
	{
		if (!Node || Node->GetGraph() != Graph)
		{
			const FString Message = FString::Printf(TEXT("Node %s is not in graph \"%s\" of Blueprint %s."),
				Node ? *Node->GetName() : TEXT("null"), *GraphName, *Blueprint->GetName());
			UE_LOGF(LogBlueprintGraphFormatterToolset, Warning, "Graph '%ls' skipped, %ls", *GraphName, *Message);
			UKismetSystemLibrary::RaiseScriptError(Message);
			return Summary;
		}
		Selection.Add(Node);
	}

	FormatInto(Graph, Summary, Selection);
	return Summary;
}

FBlueprintGraphFormatSummary UBlueprintGraphFormatterToolset::FormatAllGraphs(UBlueprint* Blueprint)
{
	FBlueprintGraphFormatSummary Summary;
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return Summary;
	}

	for (UEdGraph* Graph : CollectFormattableGraphs(Blueprint))
	{
		FormatInto(Graph, Summary);
	}
	return Summary;
}

TArray<FBlueprintGraphNodeLayout> UBlueprintGraphFormatterToolset::GetNodeLayouts(UBlueprint* Blueprint, const FString& GraphName)
{
	UEdGraph* Graph = FindGraphOrRaise(Blueprint, GraphName);
	return Graph ? FBlueprintGraphFormatterApi::MeasureGraph(Graph) : TArray<FBlueprintGraphNodeLayout>();
}
