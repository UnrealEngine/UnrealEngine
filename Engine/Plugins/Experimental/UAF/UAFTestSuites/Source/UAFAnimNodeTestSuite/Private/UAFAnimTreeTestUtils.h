// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNode/UAFAnimTreeEdGraph.h"
#include "AnimNode/UAFAnimTreeEdGraphNode.h"
#include "EdGraph/EdGraph.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"

namespace UE::UAF::AnimNode::Tests
{
	/**
	 * Adds a graph node carrying Desc to Graph.
	 *
	 * This lives in a shared header because the anim tree test files each used to declare their own
	 * copy. A unity build puts them in one translation unit, where unqualified lookup finds every
	 * copy and each call becomes ambiguous. Keep shared test helpers here rather than duplicating
	 * them per file.
	 *
	 * Name the descriptor type explicitly at the call site. TInstancedStruct<Base>::Make(Derived)
	 * has a variadic overload that would otherwise slice the argument down to Base.
	 */
	template<typename DescType>
	UUAFAnimTreeEdGraphNode* AddNode(UUAFAnimTreeEdGraph& Graph, const DescType& Desc)
	{
		FGraphNodeCreator<UUAFAnimTreeEdGraphNode> NodeCreator(Graph);
		UUAFAnimTreeEdGraphNode* Node = NodeCreator.CreateNode(/*bSelectNewNode*/ false);
		Node->NodeData = TInstancedStruct<FUAFAnimNodeDesc>::Make<DescType>(Desc);
		NodeCreator.Finalize();
		return Node;
	}
}
