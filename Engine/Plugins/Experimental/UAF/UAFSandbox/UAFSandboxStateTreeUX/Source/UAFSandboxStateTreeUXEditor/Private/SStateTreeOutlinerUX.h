// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STreeView.h"

class FMenuBuilder;
class SMenuAnchor;
class UStateTree;
class UStateTreeState;
struct FUIAction;

namespace UE::Workspace
{
	class IWorkspaceEditor;
}

namespace UE::UAF::StateTreeUX
{
	class FStateTreeUXBinding;
	enum class EStateKind : uint8;

	/**
	 * The uaf-web-ux State Tree Outliner: the hierarchy as square pills with guide lines, the main place to add,
	 * rename, retype and re-parent states. Single click selects, double click centres the State Centric View.
	 * A Group is any state with children (the design's rule), so making a Group adds a first child rather than
	 * using Unreal's Group type, which would delete the state's tasks.
	 */
	class SStateTreeOutlinerUX : public SCompoundWidget
	{
	public:
		using FItem = TWeakObjectPtr<UStateTreeState>;

		SLATE_BEGIN_ARGS(SStateTreeOutlinerUX) {}
		SLATE_END_ARGS()

		/** With a workspace the outliner follows its focused State Tree; without one, call ShowStateTree. */
		void Construct(const FArguments& InArgs, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InWorkspaceEditor);
		void ShowStateTree(UStateTree* InStateTree);

		//~ SWidget
		virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
		virtual bool SupportsKeyboardFocus() const override
		{
			return true;
		}

		/** Starts renaming a state in place, as F2 does. */
		void BeginRename(UStateTreeState* State);

	private:
		enum class EAddKind : uint8
		{
			State,
			Group,
		};

		void RequestRefresh();
		void Refresh();
		void SyncSelectionFromViewModel();

		TSharedRef<SWidget> MakeToolbar();
		TSharedRef<SWidget> MakeBarIconButton(FName IconName, const FText& ToolTip, FOnClicked OnClicked, bool bEnabled = true);
		void CommitAssetName(const FText& NewName, ETextCommit::Type CommitType);
		TSharedRef<SWidget> MakeSubBar();
		void AddTypeEntry(FMenuBuilder& MenuBuilder, const FText& Label, const FText& ToolTip, EStateKind Kind, const FUIAction& Action);
		void AddConduitEntry(FMenuBuilder& MenuBuilder, const FText& Label);
		TSharedRef<SWidget> MakeAddMenu();
		FText GetSummaryText() const;

		TSharedRef<ITableRow> MakeRow(FItem Item, const TSharedRef<STableViewBase>& OwnerTable);
		TSharedRef<SWidget> MakeRenameEditor(FItem Item);
		void GetItemChildren(FItem Item, TArray<FItem>& OutChildren) const;
		void HandleSelectionChanged(FItem Item, ESelectInfo::Type SelectInfo);
		void HandleClick(FItem Item);
		void HandleDoubleClick(FItem Item);
		void HandleExpansionChanged(FItem Item, bool bExpanded);
		FReply HandleRowDragDetected(const FGeometry& Geometry, const FPointerEvent& MouseEvent, FItem Item);
		TSharedPtr<SWidget> MakeContextMenu();

		TOptional<EItemDropZone> CanAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone Zone, FItem Target);
		FReply AcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone Zone, FItem Target);

		/** Why the drag can't be dropped on Target in Zone, or empty when it can. */
		FText GetDropRefusal(const UStateTreeState& Dragged, const UStateTreeState& Target) const;

		/** A leaf row has no inside, so its middle splits between above and below at the pointer, as the design does. */
		EItemDropZone ResolveLeafZone(const FDragDropEvent& DragDropEvent, EItemDropZone Zone, FItem Target) const;

		/** Selected state, else the centred one, else the Root: what N, G, T, F2 and the + menu act on. */
		UStateTreeState* GetCommandState() const;
		void AddBeside(EAddKind Kind);
		void AddChild(UStateTreeState& Parent, EAddKind Kind);
		void MakeGroup(UStateTreeState& State);
		void MakeState(UStateTreeState& State);
		void CycleType(UStateTreeState& State);
		void DeleteSelected();
		void DuplicateSelected();
		void OpenNewTransitionMenu(UStateTreeState& Owner);
		void CommitRename(const FText& NewName, ETextCommit::Type CommitType, FItem Item);

		TSharedPtr<FStateTreeUXBinding> Binding;
		TSharedPtr<STreeView<FItem>> Tree;
		TSharedPtr<SMenuAnchor> AddMenuAnchor;
		TArray<FItem> Roots;
		TSet<FItem> Collapsed;

		/** When each row's chevron last toggled, so it can turn rather than jump. */
		TMap<FItem, double> ChevronToggleTimes;
		FItem RenamingItem;

		/** The row being dragged over that refuses the drop, so it draws red and the drop explains itself. */
		FItem RefusedDropTarget;

		bool bRefreshPending = false;
		bool bSyncingSelection = false;
		bool bFocusRenameEditor = false;
		bool bRenameCancelled = false;
	};
}
