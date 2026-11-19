// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UEdGraph;
class UEdGraphNode;

namespace UE::GraphDsl::AnimBlueprintDsl
{
	/** Removes a node and its links, and detaches the object so its name can be reused by a new node. */
	void DestroyGraphNode(UEdGraphNode* Node);

	/** Places new nodes in columns to the left of an anchor node, by distance from it. Nodes that already
	 *  have a position elsewhere are not touched. */
	void LayoutNewNodesLeftOf(UEdGraph* Graph, const TArray<UEdGraphNode*>& NewNodes, const UEdGraphNode* Anchor);
}
