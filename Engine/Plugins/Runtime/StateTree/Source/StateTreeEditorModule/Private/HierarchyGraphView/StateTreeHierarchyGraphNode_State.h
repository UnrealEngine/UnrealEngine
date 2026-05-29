// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EdGraph/EdGraphNode.h"
#include "StateTreeHierarchyGraphNode_State.generated.h"

class SGraphNode;

namespace UE::StateTree::Editor::GraphView
{
	//UCLASS(Within = "/Script/StateTreeEditorModule.HierarchyGraph")
	UCLASS(Within = "HierarchyGraph")
	class UHierarchyGraphNode_State : public UEdGraphNode
	{
		GENERATED_BODY()

	public:
		UHierarchyGraphNode_State();

		virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
		virtual void AllocateDefaultPins() override;
		virtual TSharedPtr<SGraphNode> CreateVisualWidget() override;

		virtual bool GetCanRenameNode() const override
		{
			return false;
		}
		virtual bool CanUserDeleteNode() const override
		{
			return false;
		}
		virtual bool CanDuplicateNode() const override
		{
			return false;
		}

		// Returns the depth of this state in the hierarchy (0 for root)
		int32 GetStateDepth() const;

		FText GetStateDescription() const;
		FLinearColor GetStateColor() const;

		// Returns whether this node has any children
		bool HasChildren() const;

		TArray<UHierarchyGraphNode_State*> GetChildGraphNodes() const;

		UPROPERTY()
		FGuid StateID;

		UPROPERTY()
		FGuid ParentStateID;
	};
}
