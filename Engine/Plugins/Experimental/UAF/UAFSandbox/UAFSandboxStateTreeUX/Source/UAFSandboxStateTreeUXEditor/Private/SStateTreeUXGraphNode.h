// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SGraphNode.h"
#include "SGraphPin.h"

class UUAFSandboxStateTreeUXGraphNode;

namespace UE::UAF::StateTreeUX
{
	/**
	 * A State Graph card. Leaves show kind, name, own logic, asset and "N in - M out"; containers are boxes drawn
	 * behind their children. The header is the connect handle: click to select, drag onto another card to add a
	 * transition. Cards do not move by hand, because the layout owns their positions.
	 */
	class SStateTreeUXGraphNode : public SGraphNode
	{
	public:
		SLATE_BEGIN_ARGS(SStateTreeUXGraphNode) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, UUAFSandboxStateTreeUXGraphNode* InNode);

		//~ SGraphNode
		virtual void UpdateGraphNode() override;
		virtual void CreatePinWidgets() override;
		virtual void AddPin(const TSharedRef<SGraphPin>& PinToAdd) override;
		virtual void MoveTo(const FVector2f& NewPosition, FNodeSet& NodeFilter, bool bMarkDirty = true) override;
		virtual int32 GetSortDepth() const override;

		// A container is only its header band and edge, as a comment node is its title bar: a press in its body
		// starts a marquee or clears the selection, and a marquee selects it only by touching its header
		virtual bool CanBeSelected(const FVector2f& MousePositionInNode) const override;
		virtual FVector2f GetDesiredSizeForMarquee2f() const override;
		virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;

		//~ SWidget: a new transition can be dropped anywhere on a card, not only on its header
		virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;

	private:
		TSharedRef<SWidget> MakeLeafCard();
		TSharedRef<SWidget> MakeContainerCard();
		TSharedRef<SWidget> MakeLogicBadges() const;
		TSharedRef<SWidget> MakeSelfBadge() const;

		bool IsSelected() const;
		bool IsHoverShown() const;
		bool IsFocused() const;
		FSlateColor GetStrokeColor() const;
		FSlateColor GetFillColor() const;
		FSlateColor GetHeaderColor() const;
		FSlateColor GetDividerColor() const;
		FSlateColor GetLeafHeaderColor() const;
		FMargin GetStrokePadding() const;

		UUAFSandboxStateTreeUXGraphNode* GetStateNode() const;

		TSharedPtr<class SBox> HeaderPinSlot;
		bool bPointerOnContainerEdge = false;
	};

	/** The card header as a pin: a press selects the card, a drag starts a new transition. */
	class SStateTreeUXGraphPin : public SGraphPin
	{
	public:
		SLATE_BEGIN_ARGS(SStateTreeUXGraphPin) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, UEdGraphPin* InPin);

	protected:
		//~ SGraphPin
		virtual TSharedRef<SWidget> GetDefaultValueWidget() override;
		virtual FReply OnPinMouseDown(const FGeometry& SenderGeometry, const FPointerEvent& MouseEvent) override;

	private:
		FSlateColor GetHoverTint() const;
	};
}
