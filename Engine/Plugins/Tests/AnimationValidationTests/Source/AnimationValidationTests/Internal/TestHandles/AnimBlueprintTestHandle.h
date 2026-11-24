// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AnimBlueprint.h"
#include "EdGraph/EdGraph.h"
#include "Templates/Function.h"
#include "TestHandles/TestHandle.h"

namespace UE::AnimationValidation::Tests
{
	template<>
	struct TTestHandle<UAnimBlueprint> : TTestHandleBase<UAnimBlueprint>
	{
		using TTestHandleBase::TTestHandleBase;

		ANIMATIONVALIDATIONTESTS_API UEdGraph& AnimGraph();

		// Spawns and adds an AnimNode to the AnimGraph
		template<typename NodeType>
		NodeType& AddNode(TFunctionRef<void(NodeType&)> Setup)
		{
			FGraphNodeCreator<NodeType> NodeCreator(AnimGraph());
			NodeType* Node = NodeCreator.CreateNode();
			Setup(*Node);
			NodeCreator.Finalize();

			return *Node;
		}

		ANIMATIONVALIDATIONTESTS_API bool Compile();
	};
	using FAnimBlueprintHandle = TTestHandle<UAnimBlueprint>;
}
