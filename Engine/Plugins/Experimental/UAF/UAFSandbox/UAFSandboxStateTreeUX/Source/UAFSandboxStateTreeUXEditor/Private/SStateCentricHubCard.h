// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/SlateDelegates.h"
#include "Templates/Function.h"
#include "UAFSandboxStateTreeUXEdits.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class FAssetThumbnail;
class FStateTreeViewModel;
class SInlineEditableTextBlock;
class UStateTreeState;

namespace UE::Workspace
{
	class IWorkspaceEditor;
}

namespace UE::UAF::StateTreeUX
{
	/**
	 * The centre card of the State Centric View: header, then the animation task (or the G / R slot),
	 * enter conditions, the Logical Tasks phase boxes, and Children or Parents with the propagation strip.
	 */
	class SStateCentricHubCard : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SStateCentricHubCard) {}
			/** Where variables and functions dragged from the UAF panels are read from. */
			SLATE_ARGUMENT(TWeakPtr<UE::Workspace::IWorkspaceEditor>, WorkspaceEditor)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<FStateTreeViewModel>& InViewModel, UStateTreeState* InState);

		/** Puts the card header into rename, as double-clicking it does. */
		void BeginRename();

		//~ SWidget
		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	private:
		TSharedRef<SWidget> MakeHeader(UStateTreeState& State);
		TSharedRef<SWidget> MakeAssignAnimationButton();
		TSharedRef<SWidget> MakeKidRow(UStateTreeState& Kid, int32 Depth, bool bParentChain);
		TSharedRef<SWidget> MakeAnimationRegion(UStateTreeState& State);
		TSharedRef<SWidget> MakeEnterConditionsRegion(UStateTreeState& State);
		TSharedRef<SWidget> MakeLogicalTasksRegion(UStateTreeState& State);
		TSharedRef<SWidget> MakeFamilyRegion(UStateTreeState& State);
		TSharedRef<SWidget> MakePropagationStrip(UStateTreeState& State);

		FOnClicked MakeOpenMenuHandler(TFunction<TSharedRef<SWidget>()> MakeMenu);

		/** Accepts variables and functions dragged from the UAF panels onto a Conditions box. */
		/** A condition row dragged from this same list, which a drop on the box moves to the end. */
		bool CanAppendCondition(const FDragDropOperation& Operation, const FGuid& TransitionID) const;

		/** Accepts one animation asset dragged from the Content Browser or UAF Browser onto the card, which the state then plays. */
		TSharedRef<SWidget> MakeAnimationDropTarget(const TSharedRef<SWidget>& Content);

		/** The stock asset picker's Use Selected and Browse buttons, for the animation tile. */
		TSharedRef<SWidget> MakeAssetActionButtons(UObject* Asset);

		TSharedRef<SWidget> MakeConditionsDropTarget(const FGuid& TransitionID, const TSharedRef<SWidget>& Content);
		FOnClicked MakeDeleteNodeHandler(const FGuid& NodeID);
		void HandleNameCommitted(const FText& NewName, ETextCommit::Type CommitType);

		TWeakPtr<FStateTreeViewModel> WeakViewModel;
		TWeakObjectPtr<UStateTreeState> WeakState;
		TWeakPtr<UE::Workspace::IWorkspaceEditor> WeakWorkspaceEditor;
		TSharedPtr<SInlineEditableTextBlock> NameEditor;
		TSharedPtr<FAssetThumbnail> Thumbnail;
	};
}
