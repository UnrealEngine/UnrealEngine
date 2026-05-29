// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyGraphView/StateTreeHierarchyGraph.h"
#include "HierarchyGraphView/StateTreeHierarchyGraphSchema.h"
#include "HierarchyGraphView/StateTreeHierarchyGraphNode_State.h"

#include "Editor.h"
#include "SNodePanel.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeEditorData.h"

namespace UE::StateTree::Editor::GraphView
{
	constexpr int32 PaddingX = 25;
	constexpr int32 HorizontalSpacing = 40;
	constexpr int32 PaddingY = 25;
	constexpr int32 TitleBarHeight = 40;
	const FIntPoint DefaultNodeSize = FIntPoint(300, 50);

	UHierarchyGraph::UHierarchyGraph()
	{
		Schema = UHierarchyGraphSchema::StaticClass();
	}

	UHierarchyGraphNode_State* UHierarchyGraph::GetNode(const FGuid& StateID) const
	{
		if (const TObjectPtr<UHierarchyGraphNode_State>* NodePtr = StateIDToNode.Find(StateID))
		{
			return *NodePtr;
		}
		return nullptr;
	}

	UStateTreeState* UHierarchyGraph::GetState(const FGuid& StateID) const
	{
		TSharedPtr<FStateTreeViewModel> ViewModel = GetViewModel();
		return ViewModel ? ViewModel->GetMutableStateByID(StateID) : nullptr;
	}

	TSharedPtr<FStateTreeViewModel> UHierarchyGraph::GetViewModel() const
	{
		UStateTree* StateTree = GetTypedOuter<UStateTree>();
		UStateTreeEditingSubsystem* EditingSubsystem = GEditor ? GEditor->GetEditorSubsystem<UStateTreeEditingSubsystem>() : nullptr;
		return EditingSubsystem ? EditingSubsystem->FindOrAddViewModel(StateTree) : TSharedPtr<FStateTreeViewModel>();
	}

	void UHierarchyGraph::RebuildNodes()
	{
		TSharedPtr<FStateTreeViewModel> ViewModel = GetViewModel();
		if (!ViewModel)
		{
			return;
		}

		const ::UStateTreeEditorData* EditorData = ViewModel->GetStateTreeEditorData();
		if (!EditorData)
		{
			return;
		}

		// Make a list of the previous nodes
		TArray<UEdGraphNode*> NodesToRemove(Nodes);
		TArray<UEdGraphNode*> NodesToAdd;
		TMap<FGuid, TObjectPtr<UHierarchyGraphNode_State>> PreviousStateIDToNode(StateIDToNode);
		RootNodes.Reset();
		StateIDToNode.Reset();

		// Create nodes for all states
		EditorData->VisitHierarchy(
			[Self=this, &NodesToRemove, &NodesToAdd, &PreviousStateIDToNode](UStateTreeState& State, UStateTreeState* ParentState)
			{
				auto AddHierarchyNode = [Self, ID = State.ID, ParentState](TObjectPtr<UHierarchyGraphNode_State> Node)
					{	
						Self->StateIDToNode.Add(ID, Node);
						if (ParentState == nullptr)
						{
							Self->RootNodes.Add(Node);
						}
					};

				const FGuid ParentStateID = ParentState ? ParentState->ID : FGuid();
				if (TObjectPtr<UHierarchyGraphNode_State> PreviousNode = PreviousStateIDToNode.FindRef(State.ID))
				{
					if (PreviousNode->ParentStateID == ParentStateID)
					{
						// Keep the node
						NodesToRemove.RemoveSingleSwap(PreviousNode);
						AddHierarchyNode(PreviousNode);
						return EStateTreeVisitor::Continue;
					}
				}

				UHierarchyGraphNode_State* GraphNode = NewObject<UHierarchyGraphNode_State>(Self);
				GraphNode->StateID = State.ID;
				GraphNode->ParentStateID = ParentStateID;
				GraphNode->AllocateDefaultPins();
				NodesToAdd.Add(GraphNode);

				AddHierarchyNode(GraphNode);
				return EStateTreeVisitor::Continue;
			});


		for (UEdGraphNode* Node : NodesToRemove)
		{
			if (Node)
			{
				RemoveNode(Node);
			}
		}

		for (UEdGraphNode* Node : NodesToAdd)
		{
			AddNode(Node, false, false);
		}

		// Compute layout after nodes are created
		ComputeLayout(MakeConstArrayView(NodesToAdd));
	}

	namespace Private
	{
		bool UpdateBounds(TNotNull<UHierarchyGraphNode_State*> Node, FIntPoint MinBound, FIntPoint MaxBound)
		{
			bool bUpdate = false;
			FIntPoint NewPosition = FIntPoint(Node->NodePosX, Node->NodePosY);

			const int32 DesiredPosX = MinBound.X - PaddingX;
			if (DesiredPosX != NewPosition.X)
			{
				NewPosition.X = DesiredPosX;
				bUpdate = true;
			}
			const int32 DesiredPosY = MinBound.Y - PaddingY - TitleBarHeight;
			if (DesiredPosY != NewPosition.Y)
			{
				NewPosition.Y = DesiredPosY;
				bUpdate = true;
			}

			FIntPoint NewSize = FIntPoint(Node->NodeWidth, Node->NodeHeight);

			const int32 DesiredBoundMaxX = MaxBound.X + PaddingX;
			if (DesiredBoundMaxX != NewPosition.X + NewSize.X)
			{
				NewSize.X = DesiredBoundMaxX - NewPosition.X;
				bUpdate = true;
			}
			const int32 DesiredBoundMaxY = MaxBound.Y + PaddingY;
			if (DesiredBoundMaxY != NewSize.Y + NewPosition.Y)
			{
				NewSize.Y = DesiredBoundMaxY - NewPosition.Y;
				bUpdate = true;
			}

			if (bUpdate)
			{
				Node->NodePosX = NewPosition.X;
				Node->NodePosY = NewPosition.Y;
				Node->NodeWidth = NewSize.X;
				Node->NodeHeight = NewSize.Y;
			}
			return bUpdate;
		}
	}

	void UHierarchyGraph::ComputeLayout(TConstArrayView<UEdGraphNode*> NewNodes)
	{
		// Layout root nodes horizontally
		if (RootNodes.Num() > 0)
		{
			FIntPoint CurrentPos(0, 0);
			FIntPoint PreviousNodeSize(0, 0);
			UHierarchyGraphNode_State* PreviousNode = nullptr;

			for (UHierarchyGraphNode_State* RootNode : RootNodes)
			{
				FIntPoint PositionToUse = FIntPoint(RootNode->NodePosX, RootNode->NodePosY);

				// If previous node size didn't change and neither node is new, preserve the current node's position
				if (PreviousNode == nullptr
					|| PreviousNodeSize.X != PreviousNode->NodeWidth
					|| PreviousNodeSize.Y != PreviousNode->NodeHeight
					|| NewNodes.Contains(PreviousNode)
					|| NewNodes.Contains(RootNode))
				{
					PositionToUse = CurrentPos;
				}

				PreviousNodeSize = FIntPoint(RootNode->NodeWidth, RootNode->NodeHeight);
				ComputeNodeLayout(NewNodes, RootNode, PositionToUse);

				PreviousNode = RootNode;
				CurrentPos.X = FMath::Max(CurrentPos.X, RootNode->NodePosX + RootNode->NodeWidth + HorizontalSpacing);
			}
		}
	}

	void UHierarchyGraph::ComputeNodeLayout(TConstArrayView<UEdGraphNode*> NewNodes, TNotNull<UHierarchyGraphNode_State*> Node, FIntPoint Position) const
	{
		// Set node position & size
		Node->NodePosX = Position.X;
		Node->NodePosY = Position.Y;
		Node->NodeWidth = DefaultNodeSize.X;
		Node->NodeHeight = DefaultNodeSize.Y;

		// Get child nodes
		TArray<UHierarchyGraphNode_State*> ChildNodes = Node->GetChildGraphNodes();
		if (ChildNodes.IsEmpty())
		{
			return;
		}

		// Layout children horizontally inside the parent
		FIntPoint MaxBound = FIntPoint(TNumericLimits<int32>::Lowest(), TNumericLimits<int32>::Lowest());
		FIntPoint MinBound = FIntPoint(TNumericLimits<int32>::Max(), TNumericLimits<int32>::Max());
		FIntPoint ChildPos = Position + FIntPoint(PaddingX, PaddingY + TitleBarHeight);
		FIntPoint PreviousChildSize(0, 0);
		UHierarchyGraphNode_State* PreviousChild = nullptr;

		for (UHierarchyGraphNode_State* ChildNode : ChildNodes)
		{
			FIntPoint PositionToUse = FIntPoint(ChildNode->NodePosX, ChildNode->NodePosY);

			// If previous child size didn't change and neither node is new, preserve the current child's position
			if (PreviousChild == nullptr
				|| PreviousChildSize.X != PreviousChild->NodeWidth
				|| PreviousChildSize.Y != PreviousChild->NodeHeight
				|| NewNodes.Contains(PreviousChild)
				|| NewNodes.Contains(ChildNode))
			{
				PositionToUse = ChildPos;
			}

			PreviousChildSize = FIntPoint(ChildNode->NodeWidth, ChildNode->NodeHeight);
			ComputeNodeLayout(NewNodes, ChildNode, PositionToUse);

			MinBound.X = FMath::Min(MinBound.X, ChildNode->NodePosX);
			MinBound.Y = FMath::Min(MinBound.Y, ChildNode->NodePosY);
			MaxBound.X = FMath::Max(MaxBound.X, ChildNode->NodePosX + ChildNode->NodeWidth);
			MaxBound.Y = FMath::Max(MaxBound.Y, ChildNode->NodePosY + ChildNode->NodeHeight);
			PreviousChild = ChildNode;
			ChildPos.X = FMath::Max(ChildPos.X, ChildNode->NodePosX + ChildNode->NodeWidth + HorizontalSpacing);
		}

		// Size parent to fit children
		if (!ChildNodes.IsEmpty())
		{
			Private::UpdateBounds(Node, MinBound, MaxBound);
		}
	}

	void UHierarchyGraph::OnNodeMoved(TNotNull<UHierarchyGraphNode_State*> Node, FVector2f PreviousPosition, FVector2f NewPosition)
	{
		const FVector2f DeltaPosition = NewPosition - PreviousPosition;
		UpdateChildPositions(Node, DeltaPosition);
		UpdateParentBounds(Node);
	}

	void UHierarchyGraph::UpdateChildPositions(TNotNull<UHierarchyGraphNode_State*> Node, const FVector2f DeltaPosition)
	{
		if (!DeltaPosition.IsNearlyZero())
		{
			TArray<const UStateTreeState*, TInlineAllocator<16>> AllChildStates;
			if (const UStateTreeState* State = GetState(Node->StateID))
			{
				AllChildStates.Add(State);
			}

			while (AllChildStates.Num())
			{
				const UStateTreeState* State = AllChildStates.Pop();
				for (const UStateTreeState* ChildState : State->Children)
				{
					if (UHierarchyGraphNode_State* ChildNode = GetNode(ChildState->ID))
					{
						ChildNode->NodePosX += (int32)DeltaPosition.X;
						ChildNode->NodePosY += (int32)DeltaPosition.Y;
						AllChildStates.Add(ChildState);
					}
				}
			}
		}
	}

	void UHierarchyGraph::UpdateParentBounds(TNotNull<UHierarchyGraphNode_State*> ChildNode)
	{
		//1. take parent's bound. bound is the min size to contains all child states
		//2. if new bound != old bound
		//	then update the size, then Parent->MoveTo, that will update the parents parents

		// Find the parent state
		const UStateTreeState* ChildState = GetState(ChildNode->StateID);
		if (!ChildState || !ChildState->Parent)
		{
			return;
		}

		// Get the parent node
		UHierarchyGraphNode_State* ParentNode = GetNode(ChildState->Parent->ID);
		if (!ParentNode)
		{
			return;
		}

		TArray<UHierarchyGraphNode_State*> ChildNodes = ParentNode->GetChildGraphNodes();
		if (ChildNodes.IsEmpty())
		{
			return;
		}

		FIntPoint MaxBound = FIntPoint(TNumericLimits<int32>::Lowest(), TNumericLimits<int32>::Lowest());
		FIntPoint MinBound = FIntPoint(TNumericLimits<int32>::Max(), TNumericLimits<int32>::Max());
		for (UHierarchyGraphNode_State* Child : ChildNodes)
		{
			MinBound.X = FMath::Min(MinBound.X, Child->NodePosX);
			MinBound.Y = FMath::Min(MinBound.Y, Child->NodePosY);
			MaxBound.X = FMath::Max(MaxBound.X, Child->NodePosX + Child->NodeWidth);
			MaxBound.Y = FMath::Max(MaxBound.Y, Child->NodePosY + Child->NodeHeight);
		}

		const bool bUpdate = Private::UpdateBounds(ParentNode, MinBound, MaxBound);
		if (bUpdate)
		{
			// Recursively update parent nodes
			UpdateParentBounds(ParentNode);
		}
	}
}
