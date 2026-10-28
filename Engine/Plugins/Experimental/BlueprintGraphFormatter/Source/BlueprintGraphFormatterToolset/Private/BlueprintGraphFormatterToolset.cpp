// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintGraphFormatterToolset.h"

#include "BlueprintGraphFormatterApi.h"
#include "EdGraph/EdGraph.h"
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

	void FormatInto(UEdGraph* Graph, FBlueprintGraphFormatSummary& InOutSummary)
	{
		const FGraphFormatReport Report = FBlueprintGraphFormatterApi::FormatGraph(Graph);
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
