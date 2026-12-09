// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/WeakObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class FStateTreeViewModel;
class UStateTreeState;

namespace UE::UAF::StateTreeUX
{
	enum class EPillSize : uint8
	{
		/** 39px pill used on the State Centric View stage. */
		Large,

		/** 20px pill used in child and parent lists. */
		Small,
	};

	/**
	 * A square state pill. One click selects the state (blue, drives Details); a double-click centres it
	 * in the State Centric View (amber focus ring). Both rings show when a state is selected and centred.
 * Dragging a pill onto a transition lane authors a transition.
	 */
	/**
	 * The pill's tooltip: the state's path, and "Logic only" when an ancestor plays the pose. With the hint (the
	 * Outliner) it adds what the state is and the keys that act on it.
	 */
	FText GetPillToolTip(const UStateTreeState& State, bool bWithHint);

	class SStateTreeUXPill : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SStateTreeUXPill)
			: _Size(EPillSize::Large)
			, _Interactive(true)
		{}
			SLATE_ARGUMENT(EPillSize, Size)

			/** False where the pill is only a label and its row owns clicks and drags, as in the outliner. */
			SLATE_ARGUMENT(bool, Interactive)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<FStateTreeViewModel>& InViewModel, UStateTreeState* InState);

		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	private:
		bool IsSelected() const;
		bool IsFocused() const;
		FSlateColor GetBodyColor() const;

		TWeakPtr<FStateTreeViewModel> WeakViewModel;
		TWeakObjectPtr<UStateTreeState> WeakState;
		FLinearColor BodyColor;
		FLinearColor BodyHoverColor;
	};

	/** Selects the state without moving the State Centric View. */
	void SelectState(FStateTreeViewModel& ViewModel, UStateTreeState* State);

	/** Selects the state and centres the State Centric View on it. */
	void CentreOnState(FStateTreeViewModel& ViewModel, UStateTreeState* State);
}
