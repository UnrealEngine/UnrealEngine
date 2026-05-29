// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyGraphView/SStateTreeHierarchyGraphNode_State.h"
#include "HierarchyGraphView/StateTreeHierarchyGraph.h"
#include "HierarchyGraphView/StateTreeHierarchyGraphNode_State.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "SCommentBubble.h"
#include "SGraphPin.h"
#include "SNodePanel.h"

namespace UE::StateTree::Editor::GraphView
{
	void SHierarchyGraphNode_State::Construct(const FArguments& InArgs, TNotNull<UHierarchyGraphNode_State*> InNode)
	{
		GraphNode = InNode;
		SetCursor(EMouseCursor::Default);

		UpdateGraphNode();
		CacheDesiredSize(1.0f);

		// Set initial position from stored data
		{
			FNodeSet EmptySet;
			constexpr bool bMarkDirty = false;
			SGraphNode::MoveTo(GraphNode->GetPosition(), EmptySet, bMarkDirty);
		}
	}

	void SHierarchyGraphNode_State::MoveTo(const FVector2f& NewPosition, FNodeSet& NodeFilter, bool bMarkDirty)
	{
		const FVector2f PreviousPosition = GetPosition2f();
		SGraphNode::MoveTo(NewPosition, NodeFilter, bMarkDirty);

		// Store position in the node data
		if (UHierarchyGraphNode_State* StateNode = Cast<UHierarchyGraphNode_State>(GraphNode))
		{
			// Notify the graph to recalculate parent bounds
			if (UHierarchyGraph* Graph = StateNode->GetOuterUHierarchyGraph())
			{
				Graph->OnNodeMoved(StateNode, PreviousPosition, NewPosition);
			}
		}
	}

	FVector2D SHierarchyGraphNode_State::ComputeDesiredSize(float) const
	{
		return FVector2D(GraphNode->NodeWidth, GraphNode->NodeHeight);
	}

	void SHierarchyGraphNode_State::UpdateGraphNode()
	{
		constexpr FLinearColor BackgroundColor(FColor(177, 203, 207));

		TSharedRef<SWidget> BodyContent = SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("NoBorder"));

		GetOrAddSlot(ENodeZone::Center)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("Kismet.Comment.Background"))
					.ColorAndOpacity(FLinearColor::White)
					.BorderBackgroundColor(BackgroundColor)
					.Padding(FMargin(3.0f))
					[
						SNew(SVerticalBox)
							.ToolTipText(this, &SHierarchyGraphNode_State::GetNodeTooltip)
							+ SVerticalBox::Slot()
							.AutoHeight()
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Top)
							[
								SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("Graph.Node.TitleBackground"))
									.BorderBackgroundColor(this, &SHierarchyGraphNode_State::GetStateColor)
									.Padding(FMargin(10.f, 5.f, 5.f, 3.f))
									.HAlign(HAlign_Fill)
									.VAlign(VAlign_Center)
									[
										SNew(SInlineEditableTextBlock)
											.Style(FAppStyle::Get(), "Graph.CommentBlock.TitleInlineEditableText")
											.Text(this, &SHierarchyGraphNode_State::GetEditableNodeTitleAsText)
											.OnVerifyTextChanged(this, &SHierarchyGraphNode_State::OnVerifyNameTextChanged)
											.OnTextCommitted(this, &SHierarchyGraphNode_State::OnNameTextCommited)
											.IsReadOnly(this, &SHierarchyGraphNode_State::IsNameReadOnly)
											.IsSelected(this, &SHierarchyGraphNode_State::IsSelectedExclusively)
											.MultiLine(true)
											.ModiferKeyForNewLine(EModifierKey::Shift)
									]
							]
						+ SVerticalBox::Slot()
							.AutoHeight()
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								BodyContent
							]
					]
			];
	}

	int32 SHierarchyGraphNode_State::GetSortDepth() const
	{
		const UHierarchyGraphNode_State* StateNode = Cast<UHierarchyGraphNode_State>(GraphNode);
		return StateNode ? StateNode->GetStateDepth() + 1 : 1;
	}

	FText SHierarchyGraphNode_State::GetTitle() const
	{
		return GraphNode->GetNodeTitle(ENodeTitleType::FullTitle);
	}

	FText SHierarchyGraphNode_State::GetNodeTooltip() const
	{
		const UHierarchyGraphNode_State* StateNode = Cast<UHierarchyGraphNode_State>(GraphNode);
		return StateNode ? StateNode->GetStateDescription() : FText::GetEmpty();
	}

	FSlateColor SHierarchyGraphNode_State::GetStateColor() const
	{
		constexpr FLinearColor DefaultStateColor(FColor(31, 151, 167));

		const UHierarchyGraphNode_State* StateNode = Cast<UHierarchyGraphNode_State>(GraphNode);
		return StateNode ? StateNode->GetStateColor() : DefaultStateColor;
	}
}
