// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasGraphNodeFactory.h"

#include "UnrealCanvasBoardGraphNode.h"
#include "Widgets/SUnrealCanvasNode.h"

TSharedPtr<SGraphNode> FUnrealCanvasGraphNodeFactory::CreateNode(UEdGraphNode* Node) const
{
	if (UUnrealCanvasBoardGraphNode* UnrealCanvasNode = Cast<UUnrealCanvasBoardGraphNode>(Node))
	{
		return SNew(SUnrealCanvasNode, UnrealCanvasNode);
	}

	// Null means "not mine" -- the engine then asks the next factory, and finally falls back to the
	// default node widget. Returning anything else here would hijack other editors' graphs.
	return nullptr;
}
