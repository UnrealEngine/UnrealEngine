// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Misc/Guid.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class FStateTreeViewModel;
class UStateTree;
class UStateTreeState;
struct FPropertyChangedEvent;

namespace UE::Workspace
{
	class IWorkspaceEditor;
	struct FWorkspaceDocument;
}

namespace UE::UAF::StateTreeUX
{
	class FStateTreeUXBinding;
	enum class ETransitionLane : uint8;

	/**
	 * The uaf-web-ux State Centric View, drawn over the focused State Tree of a UAF workspace.
	 * Everything is read from and written through the shared FStateTreeViewModel, so selection and the
	 * centred state stay in step with the stock State Tree views and the workspace Details panel.
	 */
	class SStateCentricViewUX : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SStateCentricViewUX) {}
		SLATE_END_ARGS()

		/** With a workspace the view follows its focused State Tree; without one, call ShowStateTree. */
		void Construct(const FArguments& InArgs, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InWorkspaceEditor);

		void ShowStateTree(UStateTree* InStateTree);

		//~ SWidget: Delete removes the selected states, T adds a transition, Enter centres the selection, F2 renames the card
		virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
		virtual FReply OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual bool SupportsKeyboardFocus() const override
		{
			return true;
		}

	private:
		void RequestRebuild();
		void Rebuild();

		TSharedRef<SWidget> MakeToolbar(UStateTreeState& ViewState);
		TSharedRef<SWidget> MakeStage(UStateTreeState& ViewState);
		TSharedRef<SWidget> MakeLaneHeader(ETransitionLane Lane, UStateTreeState& ViewState, int32 Count);
		TSharedRef<SWidget> MakeLane(ETransitionLane Lane, UStateTreeState& ViewState);
		TSharedRef<SWidget> MakeParentPreviewCell(ETransitionLane Lane, UStateTreeState& Parent);
		TSharedRef<SWidget> MakeParentPreviewCard(UStateTreeState& Parent);
		TSharedRef<SWidget> MakeGettingStarted();
		TSharedRef<SWidget> MakeLaneDropTarget(ETransitionLane Lane, const TSharedRef<SWidget>& Content);

		/** Picks the far end of a new transition: its target for the OUT lane, its source for the IN lane. */
		void OpenAddTransitionMenu(ETransitionLane Lane);
		void AddTransitionWithState(ETransitionLane Lane, UStateTreeState* OtherState);

		int32 GetNumParentsAvailable(const UStateTreeState& ViewState) const;
		bool IsLaneCollapsed(ETransitionLane Lane) const;
		void ToggleLaneCollapsed(ETransitionLane Lane);
		void ToggleTransitionExpanded(const FGuid& TransitionID);

		FReply HandleBackgroundClicked(const FGeometry& Geometry, const FPointerEvent& MouseEvent);
		void RunCompile();

		TSharedPtr<FStateTreeUXBinding> Binding;

		/** View options. Like the design, none of these are undoable or stored in the asset. */
		int32 NumParentsShown = 0;
		bool bInLaneCollapsed = false;
		bool bOutLaneCollapsed = false;
		TSet<FGuid> ExpandedTransitions;

		bool bRebuildPending = false;
		TWeakPtr<class SStateCentricHubCard> WeakHubCard;

		/** The last compile run from this view: a one-line summary and every message, for the toolbar. */
		FText CompileSummary;
		FText CompileDetails;
		bool bCompileClean = true;
		bool bCompileStale = false;
		bool bCompiling = false;
	};
}
