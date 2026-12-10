// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// ComputeExecutionIndices is a deliberate copy of the numbering walk of UBehaviorTreeGraph::RebuildExecutionOrder
// (BTGraphHelpers::RebuildExecutionOrder, CollectDecorators and InitializeInjectedNodes in BehaviorTreeGraph.cpp) that records
// indices instead of writing them. ArrangeNodes is a copy of UBehaviorTreeGraph::AutoArrange (BTAutoArrangeHelpers in the same
// file) that takes node sizes from a functor instead of the node widgets. Both are kept so the editor file stays untouched;
// running the editor's walk through a sink and its layout through a size functor would unify them.

#include "Scripting/BehaviorTreeGraphScriptingUtils.h"

#include "Scripting/BehaviorTreeGraphScriptingUtilsPrivate.h"

#include "BehaviorTree/BTCompositeNode.h"
#include "BehaviorTree/BTDecorator.h"
#include "BehaviorTree/BTNode.h"
#include "BehaviorTree/BTService.h"
#include "BehaviorTree/BTTaskNode.h"
#include "BehaviorTree/Tasks/BTTask_RunBehavior.h"
#include "BehaviorTreeEditorTypes.h"
#include "BehaviorTreeGraph.h"
#include "BehaviorTreeGraphNode.h"
#include "BehaviorTreeGraphNode_CompositeDecorator.h"
#include "BehaviorTreeGraphNode_Decorator.h"
#include "BehaviorTreeGraphNode_Root.h"
#include "EdGraph/EdGraphPin.h"
#include "SGraphNode.h"

namespace UE::BehaviorTreeScripting::Private
{
	// BTGraphHelpers::FindGraphNodePin
	UEdGraphPin* FindGraphNodePin(UEdGraphNode* Node, EEdGraphPinDirection Dir)
	{
		for (UEdGraphPin* Pin : Node->Pins)
		{
			if (Pin->Direction == Dir)
			{
				return Pin;
			}
		}
		return nullptr;
	}

	// The root graph node's first linked node, the compiled tree's root composite, or null; UBehaviorTreeGraph::RebuildExecutionOrder's lookup.
	UBehaviorTreeGraphNode* FindRootCompositeNode(const UBehaviorTreeGraph& Graph)
	{
		for (UEdGraphNode* Node : Graph.Nodes)
		{
			if (const UBehaviorTreeGraphNode_Root* RootNode = Cast<UBehaviorTreeGraphNode_Root>(Node))
			{
				return RootNode->Pins.Num() > 0 && RootNode->Pins[0]->LinkedTo.Num() > 0
					? Cast<UBehaviorTreeGraphNode>(RootNode->Pins[0]->LinkedTo[0]->GetOwningNode())
					: nullptr;
			}
		}
		return nullptr;
	}

	// The decorator instances CollectDecorators (bInjected false) and InitializeInjectedNodes (bInjected true) number, in their order.
	TArray<UBTDecorator*> CollectDecoratorInstances(const UBehaviorTreeGraphNode& GraphNode, bool bInjected)
	{
		TArray<UBTDecorator*> DecoratorInstances;
		TArray<FBTDecoratorLogic> DecoratorOperations;
		for (const UBehaviorTreeGraphNode* MyNode : GraphNode.Decorators)
		{
			if (MyNode == nullptr || (MyNode->bInjectedNode != 0) != bInjected)
			{
				continue;
			}
			if (const UBehaviorTreeGraphNode_Decorator* MyDecoratorNode = Cast<UBehaviorTreeGraphNode_Decorator>(MyNode))
			{
				MyDecoratorNode->CollectDecoratorData(DecoratorInstances, DecoratorOperations);
			}
			else if (const UBehaviorTreeGraphNode_CompositeDecorator* MyCompositeNode = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(MyNode))
			{
				MyCompositeNode->CollectDecoratorData(DecoratorInstances, DecoratorOperations);
			}
		}
		return DecoratorInstances;
	}

	// BTGraphHelpers::RebuildExecutionOrder: root services, children in the editor's X order, each child's own decorators then its
	// injected ones (with the Run Behavior task's reserved range), a task's services, the child itself, then the child's subtree.
	void RecordExecutionOrder(const UBehaviorTreeGraphNode& RootEdNode, uint16& ExecutionIndex, TMap<const UBTNode*, int32>& Indices)
	{
		for (const UBehaviorTreeGraphNode* ServiceNode : RootEdNode.Services)
		{
			if (const UBTService* ServiceInstance = ServiceNode ? Cast<UBTService>(ServiceNode->NodeInstance) : nullptr)
			{
				Indices.Add(ServiceInstance, ExecutionIndex);
				ExecutionIndex += 1;
			}
		}

		for (const UEdGraphPin* Pin : RootEdNode.Pins)
		{
			if (Pin->Direction != EGPD_Output)
			{
				continue;
			}

			// sort connections so that they're organized the same as user can see in the editor
			TArray<UEdGraphPin*> SortedPins = Pin->LinkedTo;
			SortedPins.Sort(FCompareNodeXLocation());

			for (const UEdGraphPin* Linked : SortedPins)
			{
				const UBehaviorTreeGraphNode* GraphNode = Cast<UBehaviorTreeGraphNode>(Linked->GetOwningNode());
				if (GraphNode == nullptr)
				{
					continue;
				}

				const UBTTaskNode* TaskInstance = Cast<UBTTaskNode>(GraphNode->NodeInstance);
				const UBTCompositeNode* CompositeInstance = Cast<UBTCompositeNode>(GraphNode->NodeInstance);
				const UBTNode* ChildNode = CompositeInstance
					? static_cast<const UBTNode*>(CompositeInstance)
					: static_cast<const UBTNode*>(TaskInstance);
				if (ChildNode == nullptr)
				{
					continue;
				}

				for (const UBTDecorator* Decorator : CollectDecoratorInstances(*GraphNode, /*bInjected*/false))
				{
					Indices.Add(Decorator, ExecutionIndex);
					ExecutionIndex += 1;
				}

				// injected decorators are numbered from the index the walk then reserves for the subtree's count
				uint16 InjectedIndex = ExecutionIndex;
				for (const UBTDecorator* Decorator : CollectDecoratorInstances(*GraphNode, /*bInjected*/true))
				{
					Indices.Add(Decorator, InjectedIndex);
					InjectedIndex += 1;
				}

				// special case: subtrees
				if (const UBTTask_RunBehavior* SubtreeTask = Cast<UBTTask_RunBehavior>(TaskInstance))
				{
					ExecutionIndex += IntCastChecked<uint16>(SubtreeTask->GetInjectedNodesCount());
				}

				if (TaskInstance)
				{
					for (const UBehaviorTreeGraphNode* ServiceNode : GraphNode->Services)
					{
						if (const UBTService* ServiceInstance = ServiceNode ? Cast<UBTService>(ServiceNode->NodeInstance) : nullptr)
						{
							Indices.Add(ServiceInstance, ExecutionIndex);
							ExecutionIndex += 1;
						}
					}
				}

				Indices.Add(ChildNode, ExecutionIndex);
				ExecutionIndex += 1;

				if (CompositeInstance)
				{
					RecordExecutionOrder(*GraphNode, ExecutionIndex, Indices);
				}
			}
		}
	}

	// BTAutoArrangeHelpers, with the node size read through GetNodeSize and the position written to the node.
	using FGetNodeSize = TFunctionRef<FVector2D(const UBehaviorTreeGraphNode&)>;

	struct FNodeBoundsInfo
	{
		FVector2D SubGraphBBox = FVector2D::ZeroVector;
		TArray<FNodeBoundsInfo> Children;
	};

	void AutoArrangeNodes(UBehaviorTreeGraphNode* ParentNode, FNodeBoundsInfo& BBoxTree, float PosX, float PosY, FGetNodeSize GetNodeSize)
	{
		int32 BBoxIndex = 0;

		UEdGraphPin* Pin = FindGraphNodePin(ParentNode, EGPD_Output);
		if (Pin)
		{
			TArray<UEdGraphPin*> TempLinkedTo = Pin->LinkedTo;
			for (int32 Idx = 0; Idx < TempLinkedTo.Num(); Idx++)
			{
				UBehaviorTreeGraphNode* GraphNode = Cast<UBehaviorTreeGraphNode>(TempLinkedTo[Idx]->GetOwningNode());
				if (GraphNode && BBoxTree.Children.Num() > 0)
				{
					const FVector2D NodeSize = GetNodeSize(*GraphNode);
					AutoArrangeNodes(GraphNode, BBoxTree.Children[BBoxIndex], PosX, PosY + NodeSize.Y * 2.5f, GetNodeSize);
					GraphNode->Modify();
					GraphNode->NodePosX = static_cast<int32>(BBoxTree.Children[BBoxIndex].SubGraphBBox.X / 2.f - NodeSize.X / 2.f + PosX);
					GraphNode->NodePosY = static_cast<int32>(PosY);
					PosX += BBoxTree.Children[BBoxIndex].SubGraphBBox.X + 20.f;
					BBoxIndex++;
				}
			}
		}
	}

	void GetNodeSizeInfo(UBehaviorTreeGraphNode* ParentNode, FNodeBoundsInfo& BBoxTree, FGetNodeSize GetNodeSize)
	{
		BBoxTree.SubGraphBBox = GetNodeSize(*ParentNode);
		float LevelWidth = 0;
		float LevelHeight = 0;

		UEdGraphPin* Pin = FindGraphNodePin(ParentNode, EGPD_Output);
		if (Pin)
		{
			Pin->LinkedTo.Sort(FCompareNodeXLocation());
			for (int32 Idx = 0; Idx < Pin->LinkedTo.Num(); Idx++)
			{
				UBehaviorTreeGraphNode* GraphNode = Cast<UBehaviorTreeGraphNode>(Pin->LinkedTo[Idx]->GetOwningNode());
				if (GraphNode)
				{
					const int32 ChildIdx = BBoxTree.Children.Add(FNodeBoundsInfo());
					FNodeBoundsInfo& ChildBounds = BBoxTree.Children[ChildIdx];

					GetNodeSizeInfo(GraphNode, ChildBounds, GetNodeSize);

					LevelWidth += ChildBounds.SubGraphBBox.X + 20.f;
					if (ChildBounds.SubGraphBBox.Y > LevelHeight)
					{
						LevelHeight = ChildBounds.SubGraphBBox.Y;
					}
				}
			}

			if (LevelWidth > BBoxTree.SubGraphBBox.X)
			{
				BBoxTree.SubGraphBBox.X = LevelWidth;
			}

			BBoxTree.SubGraphBBox.Y += LevelHeight;
		}
	}
}

namespace UE::BehaviorTreeScripting
{
	TMap<const UBTNode*, int32> ComputeExecutionIndices(const UBehaviorTreeGraph& Graph)
	{
		using namespace Private;
		TMap<const UBTNode*, int32> Indices;
		const UBehaviorTreeGraphNode* RootEdNode = FindRootCompositeNode(Graph);
		const UBTCompositeNode* RootNode = RootEdNode ? Cast<UBTCompositeNode>(RootEdNode->NodeInstance) : nullptr;
		if (RootNode)
		{
			uint16 ExecutionIndex = 0;
			Indices.Add(RootNode, ExecutionIndex);
			ExecutionIndex += 1;
			RecordExecutionOrder(*RootEdNode, ExecutionIndex, Indices);
		}
		return Indices;
	}

	UBehaviorTreeGraphNode* ArrangeNodes(UBehaviorTreeGraph& Graph, TFunctionRef<FVector2D(const UBehaviorTreeGraphNode&)> GetNodeSize)
	{
		using namespace Private;
		UBehaviorTreeGraphNode* RootNode = nullptr;
		for (UEdGraphNode* Node : Graph.Nodes)
		{
			RootNode = Cast<UBehaviorTreeGraphNode_Root>(Node);
			if (RootNode)
			{
				break;
			}
		}
		if (!RootNode)
		{
			return nullptr;
		}

		FNodeBoundsInfo BBoxTree;
		GetNodeSizeInfo(RootNode, BBoxTree, GetNodeSize);
		const FVector2D RootSize = GetNodeSize(*RootNode);
		AutoArrangeNodes(RootNode, BBoxTree, 0, RootSize.Y * 2.5f, GetNodeSize);

		RootNode->Modify();
		RootNode->NodePosX = static_cast<int32>(BBoxTree.SubGraphBBox.X / 2.f - RootSize.X / 2.f);
		RootNode->NodePosY = 0;
		return RootNode;
	}

	FVector2D EstimateNodeSize(const UBehaviorTreeGraphNode& Node)
	{
		constexpr float DefaultWidth = 200.f;
		constexpr float BaseHeight = 100.f;
		constexpr float SubNodeRowHeight = 40.f;
		return FVector2D(DefaultWidth, BaseHeight + SubNodeRowHeight * (Node.Decorators.Num() + Node.Services.Num()));
	}

	FVector2D MeasureNodeSize(const UBehaviorTreeGraphNode& Node)
	{
		const TSharedPtr<SGraphNode> Widget = Node.DEPRECATED_NodeWidget.Pin();
		const FVector2D DesiredSize = Widget.IsValid() ? FVector2D(Widget->GetDesiredSize()) : FVector2D::ZeroVector;
		// a widget that has not had a prepass reports zero
		const bool bMeasured = (DesiredSize.X > 0.f) && (DesiredSize.Y > 0.f);
		return bMeasured ? DesiredSize : EstimateNodeSize(Node);
	}
}
