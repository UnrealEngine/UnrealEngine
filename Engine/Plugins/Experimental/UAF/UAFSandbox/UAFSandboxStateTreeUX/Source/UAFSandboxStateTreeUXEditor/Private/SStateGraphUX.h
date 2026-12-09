// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EdGraph/EdGraphNode.h"
#include "GraphEditor.h"
#include "StateTreeUXGraph.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class UStateTree;

namespace UE::Workspace
{
	class IWorkspaceEditor;
}

namespace UE::UAF::StateTreeUX
{
	class FStateTreeUXBinding;

	/**
	 * The uaf-web-ux State Graph: every state as a card, containers around children, transitions as wires.
	 * Selection is shared with the other State Tree views; dragging a card's header onto another adds a transition.
	 */
	class SStateGraphUX : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SStateGraphUX) {}
		SLATE_END_ARGS()

		/** With a workspace the graph follows its focused State Tree; without one, call ShowStateTree. */
		void Construct(const FArguments& InArgs, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InWorkspaceEditor);
		void ShowStateTree(UStateTree* InStateTree);

		//~ SWidget
		virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
		virtual bool SupportsKeyboardFocus() const override
		{
			return true;
		}

		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
		virtual FReply OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;

		/** Frames the whole graph with a 16px margin; automatic framing follows resizes until the user pans or zooms. */
		void FitAll();

		/** The graph editor, for tests that frame or inspect it. */
		TSharedPtr<SGraphEditor> GetGraphEditor() const
		{
			return GraphEditor;
		}

	private:
		void RequestRebuild();
		void Rebuild();
		void SyncSelectionFromViewModel();

		TSharedRef<SWidget> MakeToolbar();
		TSharedRef<SWidget> MakeFooter();
		FText GetSummaryText() const;
		FText GetZoomText() const;
		void Zoom(float Factor);

		void HandleGraphSelectionChanged(const FGraphPanelSelectionSet& Selection);
		void HandleNodeDoubleClicked(UEdGraphNode* Node);
		FActionMenuContent HandleCreateNodeMenu(UEdGraph* Graph, const UEdGraphNode* Node, const UEdGraphPin* Pin, FMenuBuilder* MenuBuilder, bool bIsDebugging);

		void FrameNode(UEdGraphNode* Node);

		/** Frames a box in graph units: the zoom that fits it with Margin screen pixels each side, capped at MaxZoom, centred. */
		void FrameBox(const FBox2D& Box, float Margin, float MaxZoom);

		/** The wire (and pip) under a screen position; false over a card or empty canvas. */
		bool HitTestWireAt(const FVector2D& ScreenPosition, int32& OutWire, int32& OutPip) const;
		FText GetWireToolTip() const;

		TSharedRef<SWidget> MakeFiltersMenu();
		FText GetFiltersLabel() const;
		void SetKindHidden(FName Kind, bool bHidden);
		void SaveFilters();

		TSharedPtr<FStateTreeUXBinding> Binding;
		TStrongObjectPtr<UUAFSandboxStateTreeUXGraph> Graph;
		TSharedPtr<SGraphEditor> GraphEditor;
		bool bRebuildPending = false;
		bool bSyncingSelection = false;
		bool bFramedOnce = false;

		/** Set by Fit, cleared by any pan or zoom the user makes; while set, a resize refits. */
		bool bAutoFit = true;

		/** Ctrl+left-drag pans, beside Unreal's right-drag (D-06 C). */
		bool bCtrlPanning = false;
		FVector2f LastPanPosition = FVector2f::ZeroVector;

		/** Enter on a selected card starts a keyboard connection; Enter on another card finishes it (D-07 B). */
		TWeakObjectPtr<UStateTreeState> PendingConnectSource;
		FVector2f LastViewLocation = FVector2f::ZeroVector;
		float LastViewZoom = 0.0f;
		FVector2f LastGraphSize = FVector2f::ZeroVector;
	};
}
