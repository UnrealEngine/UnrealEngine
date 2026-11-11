// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintProbeScope.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/Package.h"

namespace UE::BlueprintToolsets
{
	FBlueprintProbeScope::FBlueprintProbeScope(UBlueprint& InBlueprint)
		: Blueprint(InBlueprint)
		, StatusBefore(InBlueprint.Status)
	{
		const UPackage* Package = Blueprint.GetOutermost();
		bWasDirty = Package && Package->IsDirty();

		TArray<UEdGraph*> Graphs;
		Blueprint.GetAllGraphs(Graphs);
		for (const UEdGraph* Graph : Graphs)
		{
			GraphsBefore.Add(Graph);
			for (const UEdGraphNode* Node : Graph->Nodes)
			{
				NodesBefore.Add(Node);
			}
		}
	}

	FBlueprintProbeScope::~FBlueprintProbeScope()
	{
		TArray<UEdGraph*> Graphs;
		Blueprint.GetAllGraphs(Graphs);
		for (UEdGraph* Graph : Graphs)
		{
			if (!GraphsBefore.Contains(Graph))
			{
				continue;
			}
			// Copied because removal mutates the graph's node array.
			for (UEdGraphNode* Node : TArray<UEdGraphNode*>(Graph->Nodes))
			{
				if (Node != nullptr && !NodesBefore.Contains(Node))
				{
					FBlueprintEditorUtils::RemoveNode(&Blueprint, Node, /*bDontRecompile*/ true);
				}
			}
		}
		// Removing a node can take its bound graph with it, so ask again which graphs are left.
		Graphs.Reset();
		Blueprint.GetAllGraphs(Graphs);
		for (UEdGraph* Graph : Graphs)
		{
			if (!GraphsBefore.Contains(Graph))
			{
				FBlueprintEditorUtils::RemoveGraph(&Blueprint, Graph);
			}
		}

		Blueprint.Status = StatusBefore;
		if (UPackage* Package = Blueprint.GetOutermost())
		{
			Package->SetDirtyFlag(bWasDirty);
		}
	}
}
