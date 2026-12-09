// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Guid.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class FMenuBuilder;
class FStateTreeViewModel;
class UStateTreeState;

namespace UE::Workspace
{
	class IWorkspaceEditor;
}

namespace UE::UAF::StateTreeUX
{
	enum class ETransitionLane : uint8
	{
		In,
		Out,
	};

	/**
	 * One row of a Transitions In / Out lane: a square track slab butted against the pill of the state at
	 * the far end. The track is the transition, the pill is the other state; each is clicked on its own.
	 */
	class SStateCentricTransitionRow : public SCompoundWidget
	{
	public:
		DECLARE_DELEGATE_OneParam(FOnToggleExpanded, const FGuid& /*TransitionID*/);

		SLATE_BEGIN_ARGS(SStateCentricTransitionRow)
			: _Lane(ETransitionLane::Out)
			, _PriorityNumber(0)
			, _IsExpanded(false)
		{}
			SLATE_ARGUMENT(ETransitionLane, Lane)

			/** Place in the owner's evaluation order. Shown on OUT rows only, because priority belongs to the owner's list. */
			SLATE_ARGUMENT(int32, PriorityNumber)
			SLATE_ARGUMENT(bool, IsExpanded)
			SLATE_EVENT(FOnToggleExpanded, OnToggleExpanded)

			/** Where variables and functions dragged from the UAF panels are read from. */
			SLATE_ARGUMENT(TWeakPtr<UE::Workspace::IWorkspaceEditor>, WorkspaceEditor)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<FStateTreeViewModel>& InViewModel, UStateTreeState* InOwnerState, const FGuid& InTransitionID);

		//~ SWidget: OUT rows reorder by dragging their track, and retarget when a state pill is dropped on them
		virtual FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	private:
		enum class EDropZone : uint8
		{
			None,
			Above,
			Below,
			Retarget,
		};

		TSharedRef<SWidget> MakeTrack(const FArguments& InArgs, UStateTreeState& OwnerState);
		TSharedRef<SWidget> MakeFarEnd(UStateTreeState& OwnerState);
		TSharedRef<SWidget> MakeExpandedBody(UStateTreeState& OwnerState);

		FReply HandleTrackMouseDown(const FGeometry& Geometry, const FPointerEvent& MouseEvent);
		FReply HandleTrackDoubleClick(const FGeometry& Geometry, const FPointerEvent& MouseEvent);
		FReply HandleCaretClicked();
		FSlateColor GetTrackColor() const;
		FReply HandleDeleteClicked();
		FReply HandleAddConditionClicked();
		EVisibility GetHoverOnlyVisibility() const;
		void ShowContextMenu();
		void FillRetargetMenu(FMenuBuilder& MenuBuilder);
		EDropZone GetDropZone(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) const;

		TWeakPtr<FStateTreeViewModel> WeakViewModel;
		bool IsTransitionSelected() const;

		TWeakObjectPtr<UStateTreeState> WeakOwnerState;
		FGuid TransitionID;
		ETransitionLane Lane = ETransitionLane::Out;
		bool bIsExpanded = false;
		FOnToggleExpanded OnToggleExpanded;
		TSharedPtr<SWidget> TrackWidget;
		TWeakPtr<UE::Workspace::IWorkspaceEditor> WeakWorkspaceEditor;
		EDropZone DropZone = EDropZone::None;
	};
}
