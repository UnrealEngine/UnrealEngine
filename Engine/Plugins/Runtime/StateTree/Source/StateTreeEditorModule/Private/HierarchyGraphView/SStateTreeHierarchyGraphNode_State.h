// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SGraphNodeResizable.h"

namespace UE::StateTree::Editor::GraphView
{
	class SHierarchyGraph;
	class UHierarchyGraphNode_State;

	class SHierarchyGraphNode_State : public SGraphNode
	{
	public:
		SLATE_BEGIN_ARGS(SHierarchyGraphNode_State) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, TNotNull<UHierarchyGraphNode_State*> InNode);

		virtual FVector2D ComputeDesiredSize(float) const override;

		virtual void MoveTo(const FVector2f& NewPosition, FNodeSet& NodeFilter, bool bMarkDirty = true) override;
		virtual void UpdateGraphNode() override;

		int32 GetSortDepth() const;
		FText GetTitle() const;
		FText GetNodeTooltip() const;
		FSlateColor GetStateColor() const;

	private:
		TWeakPtr<SHierarchyGraph> GraphPanel;
	};
}
