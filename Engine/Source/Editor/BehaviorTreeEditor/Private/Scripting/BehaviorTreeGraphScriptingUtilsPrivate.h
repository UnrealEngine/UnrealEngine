// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "HAL/Platform.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"

class UBehaviorTreeGraph;
class UBehaviorTreeGraphNode;
class UBTNode;

/**
 * Graph walks the script API needs from a Behavior Tree graph that may not be open in an editor.
 * Copies of the editor's numbering walk and Auto Arrange layout; see the note at the top of BehaviorTreeGraphScriptingUtils.cpp.
 */
namespace UE::BehaviorTreeScripting
{
	/**
	 * Numbers the node instances as UBehaviorTreeGraph::RebuildExecutionOrder does, on the same walk, without writing anything.
	 * Nodes the root does not reach and the root-level decorators (compiled without an index) have no entry.
	 * @param Graph The graph to number.
	 * @return Execution index by node instance.
	 */
	TMap<const UBTNode*, int32> ComputeExecutionIndices(const UBehaviorTreeGraph& Graph);

	/**
	 * Lays the tree out under the root as the editor's Auto Arrange does, taking each node's size from GetNodeSize;
	 * no zoom, no widget access. Only a node's first output pin is followed, so a Simple Parallel's background branch stays put.
	 * Every moved node, the root included, is recorded for undo.
	 * @param Graph The graph to arrange.
	 * @param GetNodeSize The size each node occupies.
	 * @return The root graph node that was arranged, or null when the graph has none.
	 */
	UBehaviorTreeGraphNode* ArrangeNodes(UBehaviorTreeGraph& Graph
		, TFunctionRef<FVector2D(const UBehaviorTreeGraphNode&)> GetNodeSize);

	/**
	 * A node's size for layout: its widget's desired size while the graph is open in an editor and the widget has one,
	 * EstimateNodeSize otherwise.
	 */
	FVector2D MeasureNodeSize(const UBehaviorTreeGraphNode& Node);
}
