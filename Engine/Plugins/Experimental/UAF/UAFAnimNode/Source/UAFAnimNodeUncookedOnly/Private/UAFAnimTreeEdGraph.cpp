// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/UAFAnimTreeEdGraph.h"

#include "AnimNode/UAFAnimTreeEdGraphOutputNode.h"
#include "AnimNode/UAFAnimTree_EditorData.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFAnimTreeEdGraph)

UUAFAnimTreeEdGraphOutputNode* UUAFAnimTreeEdGraph::FindOutputNode() const
{
	for (UEdGraphNode* Node : Nodes)
	{
		if (UUAFAnimTreeEdGraphOutputNode* OutputNode = Cast<UUAFAnimTreeEdGraphOutputNode>(Node))
		{
			return OutputNode;
		}
	}

	return nullptr;
}

UE::UAF::UUAFAnimTree* UUAFAnimTreeEdGraph::GetAnimTree() const
{
	return GetTypedOuter<UE::UAF::UUAFAnimTree>();
}

void UUAFAnimTreeEdGraph::MarkModifiedForCompile()
{
	bModifiedSinceCompile = true;

	// Setting the flag alone only makes the toolbar badge go stale; the asset also has to be told, or auto compile
	// never fires. Every edit routes through here so the two cannot drift apart.
	if (UUAFAnimTree_EditorData* EditorData = GetTypedOuter<UUAFAnimTree_EditorData>())
	{
		EditorData->NotifyAnimTreeGraphModified();
	}
}

void UUAFAnimTreeEdGraph::PostEditUndo()
{
	Super::PostEditUndo();

	// An undo that adds or removes nodes leaves the panel showing the pre-undo widget set, so rebuild it. Doing this
	// on the graph rather than on each node means one rebuild per undo however many nodes it restored.
	MarkModifiedForCompile();
	NotifyGraphChanged();
}
