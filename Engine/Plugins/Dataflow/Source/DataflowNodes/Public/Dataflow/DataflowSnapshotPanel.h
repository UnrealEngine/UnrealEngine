// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API DATAFLOWNODES_API

class FDataflowSnapshotSetListViewBuilder;
class SBox;
class SButton;
class STextBlock;

/**
 * Stand-alone snapshot list widget for embedding alongside (not inside) the dataflow node-details view.
 * Lives outside that view's IsEnabled cascade so the snapshot list remains editable even when the rest of the details view is forced read-only
 * (e.g. asset-side snapshot overrides on a read-only asset).
 *
 * Toolkit usage:
 *   1. Construct once with policy predicates and place in the desired layout slot.
 *   2. Call SetBoundAsset() when the editor's bound asset changes.
 *   3. Call SetSelectedNode() when the graph selection changes.
 *
 * The panel collapses to invisible whenever the selected node is not a tool node (or no node is selected).
 */
class SDataflowSnapshotPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SDataflowSnapshotPanel) {}
		/**
		* Returns whether the underlying dataflow graph is currently editable.
		* Used to gate node-owned snapshot edits (overrides are always editable).
		*/
		SLATE_ARGUMENT(TFunction<bool()>, IsGraphEditable)
		/**
		* Returns whether the bound asset is a derived instance (has a reference asset that is not itself).
		* The override button is only visible when this is true.
		*/
		SLATE_ARGUMENT(TFunction<bool()>, IsBoundAssetDerivedFromReference)
		/**
		* Invoked just before the override state is mutated (Add or Clear).
		* Toolkit binds this to shut down any active tool: the tool was launched against the current override-resolved storage, and changing what storage exists pulls the rug out.
		*/
		SLATE_ARGUMENT(TFunction<void()>, OnPreOverrideChange)
		/**
		* Invoked after an edit that changes which snapshot the node resolves to (activate or delete) - not for display-only edits such as rename or lock.
		* Toolkit binds this to relaunch any active tool, which otherwise keeps serving the snapshot it read when it started and writes it back over this edit on accept.
		*/
		SLATE_ARGUMENT(TFunction<void()>, OnSnapshotSetModified)
	SLATE_END_ARGS()

	UE_API SDataflowSnapshotPanel();
	UE_API ~SDataflowSnapshotPanel();

	UE_API void Construct(const FArguments& InArgs);

	UE_API void SetBoundAsset(UObject* InBoundAsset);
	UE_API void SetSelectedNode(const FGuid& InNodeGuid);

private:
	void RebuildFromSelection();

	bool IsGraphEditable() const;
	bool IsBoundAssetDerivedFromReference() const;
	bool HasValidToolNode() const;

	TWeakObjectPtr<UObject> WeakBoundAsset;
	FGuid SelectedNodeGuid;

	TUniquePtr<FDataflowSnapshotSetListViewBuilder> Builder;

	TFunction<bool()> IsGraphEditableFn;
	TFunction<bool()> IsBoundAssetDerivedFromReferenceFn;
	TFunction<void()> OnPreOverrideChangeFn;
	TFunction<void()> OnSnapshotSetModifiedFn;

	TSharedPtr<SBox>        ListContainer;
	TSharedPtr<STextBlock>  HeaderText;
	TSharedPtr<STextBlock>  SourceText;
	TSharedPtr<SButton>     OverrideButton;
};

#undef UE_API

#endif // WITH_EDITOR
