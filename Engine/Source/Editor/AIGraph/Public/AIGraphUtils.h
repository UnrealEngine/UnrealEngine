// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/IntRect.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "Misc/NotNull.h"
#include "Templates/Function.h"

class UAIGraph;
class UAIGraphNode;
class UEdGraph;
class UEdGraphNode;
class UEdGraphNode_Comment;

namespace UE::AIGraph
{
	/**
	 * Exports graph nodes to text the way the editor's copy does: every AI node brings its subnodes.
	 * A copy of FAIGraphEditor::CopySelectedNodes, see the note at the top of AIGraphUtils.cpp.
	 * @param Roots Nodes to export, all from one graph. A subnode whose owner is also in Roots is, as in the editor, stamped
	 *              twice; pick owners or lone subnodes, not both.
	 *              Nodes of a non-duplicable class (the graph root) are exported but skipped on paste.
	 *              A read-only instance such as an injected decorator is pasted, as in the editor, and the copy keeps its injected, read-only flags.
	 *              Under a Run Behavior task the next injected-node refresh replaces it when that task's subtree cache is stale:
	 *              always for a freshly pasted task, otherwise only after its subtree changes.
	 * @param bWithDescendants Also export every node reachable through the roots' output pins.
	 * @return The text PasteNodesFromText and the editor's paste accept.
	 */
	AIGRAPH_API FString ExportNodesToText(TConstArrayView<UEdGraphNode*> Roots, bool bWithDescendants);

	/** Called with the pasted nodes and their new-to-old guid map before the graph recompiles. */
	using FPasteFixup = TFunctionRef<void(const TSet<UEdGraphNode*>& PastedNodes, const TMap<FGuid, FGuid>& NewToOldGuid)>;

	/**
	 * Imports text from ExportNodesToText into Graph the way the editor's paste does. The caller owns the transaction.
	 * A copy of FAIGraphEditor::PasteNodesHere, see the note at the top of AIGraphUtils.cpp.
	 * @param Graph Target graph; a UAIGraph gets LockUpdates/UnlockUpdates, UpdateClassData and OnNodesPasted around the import.
	 * @param Text Output of ExportNodesToText or the editor's copy.
	 * @param Location Where the pasted top-level nodes are centred, keeping their relative layout.
	 * @param SubnodeParent Owner for pasted subnodes whose owner is not in the text, used only when the text holds no top-level node;
	 *                      such subnodes stay unattached otherwise or when null. Subnodes whose owner is pasted always attach to that owner.
	 * @param Fixup Called with the pasted nodes and their new-to-old guid map before the graph is updated.
	 * @return Every imported node, subnodes included.
	 */
	AIGRAPH_API TSet<UEdGraphNode*> PasteNodesFromText(TNotNull<UEdGraph*> Graph, const FString& Text, const FVector2D& Location
		, UAIGraphNode* SubnodeParent, FPasteFixup Fixup);

	/** Extent assumed for a node that carries no size; only resizable nodes (comment boxes) write NodeWidth and NodeHeight. */
	constexpr int32 UnmeasuredNodeWidth = 200;
	constexpr int32 UnmeasuredNodeHeight = 100;

	/** Largest padding AddCommentBoxAroundNodes accepts. */
	constexpr int32 MaxCommentBoxPadding = 100000;

	/** Largest absolute coordinate a comment box edge may reach; the editor's float-to-int casts stay exact and checked casts cannot trip. */
	constexpr int32 MaxCommentBoxCoordinate = 1 << 24;

	/**
	 * The rectangle a node covers in graph space, from its position and recorded size.
	 * @param Node any graph node; a node without a recorded size counts as UnmeasuredNodeWidth by UnmeasuredNodeHeight
	 * @return the rectangle from the node's position, its far edge saturated at the int32 limit
	 */
	AIGRAPH_API FIntRect GetNodeRect(const UEdGraphNode& Node);

	/**
	 * The rectangle from a position and a size, the far edge saturated at the int32 limit.
	 * @param Position the node's NodePosX and NodePosY
	 * @param Width the node's width; anything below one counts as one
	 * @param Height the node's height; anything below one counts as one
	 * @return the rectangle
	 */
	AIGRAPH_API FIntRect MakeNodeRect(const FIntPoint& Position, int32 Width, int32 Height);

	/** The rectangle a node covers; GetNodeRect for graphs whose nodes record their size, a schema's own measure otherwise. */
	using FNodeRectFunction = TFunctionRef<FIntRect(const UEdGraphNode&)>;

	/**
	 * Whether AddCommentBoxAroundNodes would accept these arguments; raises the refusal otherwise.
	 * @param Graph the graph to add to
	 * @param Nodes the nodes to enclose
	 * @param Padding the padding around them
	 * @param NodeRect the rectangle each node covers, for the coordinate-range check of the padded box
	 * @return true when the arguments are acceptable, false after a raise
	 */
	AIGRAPH_API bool CheckCommentBoxNodes(const UAIGraph* Graph, TConstArrayView<UEdGraphNode*> Nodes, int32 Padding, FNodeRectFunction NodeRect);

	/**
	 * Whether AddCommentBoxAt would accept this rectangle; raises the refusal otherwise.
	 * @param Rect the box's bounds
	 * @return true when the rectangle has area and lies within MaxCommentBoxCoordinate, false after a raise
	 */
	AIGRAPH_API bool CheckCommentBoxRect(const FIntRect& Rect);

	/**
	 * Adds a comment box around nodes of an AI graph, in a transaction, the way the editor's Add Comment does for a selection.
	 * @param Graph the graph to add to; raises when null
	 * @param Text the box's comment text
	 * @param Nodes the nodes to enclose, all in Graph; raises when empty, when one is null or when one is not in Graph
	 * @param Padding space between the nodes' bounds and the box on every side; raises when negative or above MaxCommentBoxPadding
	 * @param NodeRect the rectangle each node covers; raises when the padded box would exceed MaxCommentBoxCoordinate
	 * @return the new box, registered as the owner of Nodes; null after a raise
	 */
	AIGRAPH_API UEdGraphNode_Comment* AddCommentBoxAroundNodes(UAIGraph* Graph, const FString& Text, TConstArrayView<UEdGraphNode*> Nodes
		, int32 Padding, FNodeRectFunction NodeRect);

	/**
	 * Adds a comment box covering a rectangle of an AI graph, in a transaction.
	 * @param Graph the graph to add to; raises when null
	 * @param Text the box's comment text
	 * @param Rect the box's bounds in graph space; raises when it has no area or exceeds MaxCommentBoxCoordinate
	 * @return the new box, with no registered nodes; null after a raise
	 */
	AIGRAPH_API UEdGraphNode_Comment* AddCommentBoxAt(UAIGraph* Graph, const FString& Text, const FIntRect& Rect);

	/**
	 * The comment boxes of an AI graph.
	 * @param Graph the graph to read; raises when null
	 * @return every comment box in the graph's node list, in that order
	 */
	AIGRAPH_API TArray<UEdGraphNode_Comment*> GetCommentBoxes(const UAIGraph* Graph);

	/**
	 * The nodes a comment box holds: the ones registered with it that are still in its graph, or, when none qualifies
	 * (none is registered, or every registered node is gone from the graph), the ones whose rectangle lies inside the box.
	 * @param CommentBox a box in an AI graph; raises when null or when its graph is not a UAIGraph
	 * @param NodeRect the rectangle each node covers, for the geometric fallback
	 * @return the member nodes, comment boxes excluded
	 */
	AIGRAPH_API TArray<UEdGraphNode*> GetNodesInCommentBox(const UEdGraphNode_Comment* CommentBox, FNodeRectFunction NodeRect);

	/**
	 * Removes a comment box from its AI graph, in a transaction; the nodes it held stay.
	 * @param CommentBox a box in an AI graph; raises when null or when it is not in the node list of a UAIGraph
	 */
	AIGRAPH_API void RemoveCommentBox(UEdGraphNode_Comment* CommentBox);
}
