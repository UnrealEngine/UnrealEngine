// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNode/UAFAnimTreeGraphUtils.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Math/MathFwd.h"

class UEdGraphNode;
class UObject;
class UUAFAnimTreeEdGraph;
class UUAFAnimTreeEdGraphNode;

#define UE_API UAFANIMNODEEDITOR_API

/**
 * Utility functions for editing UAFAnimTree assets
 */
namespace UE::UAF::AnimNodeEditor::AnimTreeGraph
{
	using FGraphBuildResult = UncookedOnly::AnimTreeGraph::FGraphBuildResult;

	/**
	 * Assign an Asset to a Node, keeping whatever settings survive the change of descriptor type.
	 * Returns false and leaves the node unchanged when the asset has no registered factory, or when the factory refuses
	 * it. An asset of a registered class that the factory refuses also shows a notification.
	 */
	UE_API bool SetNodeAsset(UUAFAnimTreeEdGraphNode& Node, UObject* Asset);

	/**
	 * Serialises the anim tree nodes in Selection, connections between them included, ready for the clipboard.
	 * Returns an empty string when the selection holds nothing that can be copied.
	 */
	UE_API FString ExportNodesToText(const TSet<UObject*>& Selection);

	/**
	 * Whether PastedText is something this graph can turn into nodes.
	 * including: Nodes copied from a graph, an FUAFAnimNodeDesc(or Ex) copied from a details panel, or a reference to an asset that has a registered factory.
	 */
	UE_API bool CanPasteText(const UUAFAnimTreeEdGraph& Graph, const FString& PastedText);

	/** Creates nodes from PastedText near Location. Returns what was created, empty if nothing was understood. */
	UE_API FGraphBuildResult PasteText(UUAFAnimTreeEdGraph& Graph, const FVector2f& Location, const FString& PastedText);

	/**
	 * Makes the compiler message badge on node widgets get updated as messages are added and removed.
	 * Compiles reach this from UAFAnimNodeUncookedOnly through FUAFAnimTreeGraphEditorHooks::OnCompilerMessagesChanged.
	 */
	UE_API void RefreshNodeCompilerMessageWidgets(const UUAFAnimTreeEdGraph& Graph);

	/** Arranges every node reachable from the output node, leaves on the left and the output on the right. */
	UE_API void LayoutGraph(UUAFAnimTreeEdGraph& Graph);

	/** Moves Root's top left corner to RootTopLeft, then arranges its subtree out to the left of it. */
	UE_API void LayoutSubtree(UUAFAnimTreeEdGraphNode& Root, const FVector2f& RootTopLeft);

	/**
	 * Arranges everything feeding Root, leaving Root itself where the user put it.
	 */
	UE_API void LayoutSubtreeInPlace(UEdGraphNode& Root);
}

#undef UE_API
