// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EdGraph/EdGraph.h"
#include "StateTreeHierarchyGraph.generated.h"

class FStateTreeViewModel;
class UStateTreeState;

namespace UE::StateTree::Editor::GraphView
{
	class UHierarchyGraphNode_State;

	UCLASS(Within = StateTreeEditorData)
	class UHierarchyGraph : public UEdGraph
	{
		GENERATED_BODY()

	public:
		UHierarchyGraph();

		UHierarchyGraphNode_State* GetNode(const FGuid& StateID) const;
		UStateTreeState* GetState(const FGuid& StateID) const;

		TSharedPtr<FStateTreeViewModel> GetViewModel() const;
		TConstArrayView<TObjectPtr<UHierarchyGraphNode_State>> GetRootNodes() const
		{
			return MakeArrayView(RootNodes);
		}

		void RebuildNodes();

		// Called when a node moves - recalculates parent bounds and child nodes
		void OnNodeMoved(TNotNull<UHierarchyGraphNode_State*> Node, FVector2f PreviousPosition, FVector2f NewPosition);

	private:
		// Compute and update layout for all new nodes
		void ComputeLayout(TConstArrayView<UEdGraphNode*> NewNodes);
		void ComputeNodeLayout(TConstArrayView<UEdGraphNode*> NewNodes, TNotNull<UHierarchyGraphNode_State*> Node, FIntPoint ParentPosition) const;

		void UpdateChildPositions(TNotNull<UHierarchyGraphNode_State*> Node, const FVector2f DeltaPosition);
		void UpdateParentBounds(TNotNull<UHierarchyGraphNode_State*> ChildNode);

		UPROPERTY()
		TArray<TObjectPtr<UHierarchyGraphNode_State>> RootNodes;

		UPROPERTY()
		TMap<FGuid, TObjectPtr<UHierarchyGraphNode_State>> StateIDToNode;
	};
}
