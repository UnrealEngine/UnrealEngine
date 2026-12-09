// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/DataflowSnapshotPanel.h"

#if WITH_EDITOR

#include "Dataflow/Customization/DataflowToolNodeSnapshotCustomization.h"
#include "Dataflow/DataflowToolNode.h"

#include "DetailLayoutBuilder.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "DataflowSnapshotPanel"

SDataflowSnapshotPanel::SDataflowSnapshotPanel() = default;
SDataflowSnapshotPanel::~SDataflowSnapshotPanel() = default;

bool SDataflowSnapshotPanel::IsGraphEditable() const
{
	return IsGraphEditableFn ? IsGraphEditableFn() : true;
}

bool SDataflowSnapshotPanel::IsBoundAssetDerivedFromReference() const
{
	return IsBoundAssetDerivedFromReferenceFn ? IsBoundAssetDerivedFromReferenceFn() : false;
}

bool SDataflowSnapshotPanel::HasValidToolNode() const
{
	UObject* BoundAsset = WeakBoundAsset.Get();
	return BoundAsset
		&& SelectedNodeGuid.IsValid()
		&& FDataflowToolNode::IsSnapshotOverridesSupported(BoundAsset, SelectedNodeGuid);
}

void SDataflowSnapshotPanel::Construct(const FArguments& InArgs)
{
	IsGraphEditableFn = InArgs._IsGraphEditable;
	IsBoundAssetDerivedFromReferenceFn = InArgs._IsBoundAssetDerivedFromReference;
	OnPreOverrideChangeFn = InArgs._OnPreOverrideChange;
	OnSnapshotSetModifiedFn = InArgs._OnSnapshotSetModified;

	// The panel itself is hidden whenever the current selection is not a tool node.
	SetVisibility(MakeAttributeLambda([this]() -> EVisibility
	{
		return HasValidToolNode() ? EVisibility::Visible : EVisibility::Collapsed;
	}));

	Builder = MakeUnique<FDataflowSnapshotSetListViewBuilder>();

	ChildSlot
	[
		SNew(SVerticalBox)

		// Header strip: title + source indicator + override action button
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(4.f, 2.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SAssignNew(HeaderText, STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFontBold())
				.Text(LOCTEXT("PanelTitle", "Snapshots"))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			.Padding(FMargin(4.f, 0.f))
			[
				SAssignNew(SourceText, STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SAssignNew(OverrideButton, SButton)
				.ContentPadding(FMargin(6.f, 2.f))
				.Visibility_Lambda([this]() -> EVisibility
				{
					// Only meaningful for derived assets: a non-derived asset has nothing to
					// override away from (it IS the reference, or there is no reference at all).
					return (HasValidToolNode() && IsBoundAssetDerivedFromReference())
						? EVisibility::Visible : EVisibility::Collapsed;
				})
				.OnClicked_Lambda([this]() -> FReply
				{
					UObject* BoundAsset = WeakBoundAsset.Get();
					if (BoundAsset && SelectedNodeGuid.IsValid())
					{
						// An active tool was launched against whichever snapshot storage was current at the time.
						// Switching override on/off swaps that storage out from under it, so the toolkit must tear the tool down before we mutate.
						if (OnPreOverrideChangeFn)
						{
							OnPreOverrideChangeFn();
						}

						// Detach the subscription BEFORE mutating the property-bag entry that holds the currently-subscribed FDataflowToolNodeSnapshotSet.
						// Both Add and Clear paths can destroy or replace that storage, which would leave the builder holding a dangling raw pointer;
						// the re-subscribe happens automatically inside RebuildFromSelection -> Initialize.
						if (Builder.IsValid())
						{
							Builder->Unsubscribe();
						}

						if (FDataflowToolNode::GetSnapshotOverrides(BoundAsset, SelectedNodeGuid))
						{
							FDataflowToolNode::ClearSnapshotOverrides(BoundAsset, SelectedNodeGuid);
						}
						else
						{
							FDataflowToolNode::AddSnapshotOverrides(BoundAsset, SelectedNodeGuid);
						}
						RebuildFromSelection();
					}
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text_Lambda([this]() -> FText
					{
						UObject* BoundAsset = WeakBoundAsset.Get();
						const bool bHasOverride = (BoundAsset
							&& SelectedNodeGuid.IsValid()
							&& FDataflowToolNode::GetSnapshotOverrides(BoundAsset, SelectedNodeGuid) != nullptr);
						return bHasOverride
							? LOCTEXT("ClearOverrideButton", "Clear Override")
							: LOCTEXT("AddOverrideButton",   "Add Override");
					})
				]
			]
		]

		// List view container
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		.Padding(FMargin(4.f, 0.f))
		[
			SAssignNew(ListContainer, SBox)
		]
	];

	RebuildFromSelection();
}

void SDataflowSnapshotPanel::SetBoundAsset(UObject* InBoundAsset)
{
	if (WeakBoundAsset.Get() == InBoundAsset)
	{
		return;
	}
	WeakBoundAsset = InBoundAsset;
	RebuildFromSelection();
}

void SDataflowSnapshotPanel::SetSelectedNode(const FGuid& InNodeGuid)
{
	if (SelectedNodeGuid == InNodeGuid)
	{
		return;
	}
	SelectedNodeGuid = InNodeGuid;
	RebuildFromSelection();
}

void SDataflowSnapshotPanel::RebuildFromSelection()
{
	if (!Builder.IsValid() || !ListContainer.IsValid())
	{
		return;
	}

	const FGuid CapturedGuid = SelectedNodeGuid;
	const TWeakObjectPtr<UObject> CapturedAsset = WeakBoundAsset;

	auto GetBoundAsset = [CapturedAsset]() -> UObject*
	{
		return CapturedAsset.Get();
	};

	const bool bHasValidNode = CapturedGuid.IsValid()
		&& FDataflowToolNode::IsSnapshotOverridesSupported(GetBoundAsset(), CapturedGuid);

	if (!bHasValidNode)
	{
		ListContainer->SetContent(
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text(LOCTEXT("NoSelection", "Select a tool node to view its snapshots."))
		);
		if (SourceText.IsValid())
		{
			SourceText->SetText(FText::GetEmpty());
		}
		return;
	}

	auto GetSnapshotSet = [CapturedAsset, CapturedGuid]() -> FDataflowToolNodeSnapshotSet*
	{
		UObject* BoundAsset = CapturedAsset.Get();
		if (!BoundAsset)
		{
			return nullptr;
		}
		if (FDataflowToolNodeSnapshotSet* OverrideSet = FDataflowToolNode::GetSnapshotOverrides(BoundAsset, CapturedGuid))
		{
			return OverrideSet;
		}
		return FDataflowToolNode::GetNodeOwnedSnapshots(BoundAsset, CapturedGuid);
	};

	// Overrides are always editable from the panel (that's the whole point — let users edit
	// asset-side snapshots even when the rest of the details view is read-only).
	// Node-owned snapshots follow the graph's editability: if the graph is disabled (e.g.
	// because a tool is in accept-state), there's no path to actually apply the edit, so the
	// list should reflect that read-only state.
	const TWeakObjectPtr<UObject> CapturedAssetForEdit = WeakBoundAsset;
	const FGuid CapturedGuidForEdit = SelectedNodeGuid;
	const TWeakPtr<SDataflowSnapshotPanel> WeakThis = StaticCastWeakPtr<SDataflowSnapshotPanel>(this->AsWeak());
	auto IsEditable = [WeakThis, CapturedAssetForEdit, CapturedGuidForEdit]() -> bool
	{
		UObject* BoundAsset = CapturedAssetForEdit.Get();
		if (BoundAsset && FDataflowToolNode::GetSnapshotOverrides(BoundAsset, CapturedGuidForEdit))
		{
			return true;
		}
		const TSharedPtr<SDataflowSnapshotPanel> ShareThis = WeakThis.Pin();
		
		return ShareThis.IsValid()
			? ShareThis->IsGraphEditable()
			: false;
	};

	auto OnPreChange  = []() {};

	// Snapshot list mutations that target the override set broadcast on the override's
	// own delegate — the node subscribes only to its node-owned set, so it never sees
	// those changes. Invalidate here to close that gap. For the node-owned path the
	// node's delegate subscription already invalidates; a second invalidate is harmless.
	auto OnPostChange = [CapturedAssetForEdit, CapturedGuidForEdit]()
	{
		if (UObject* BoundAsset = CapturedAssetForEdit.Get())
		{
			FDataflowToolNode::InvalidateNode(BoundAsset, CapturedGuidForEdit);
		}
	};

	// Invalidation alone does not reach a running tool: it holds the snapshot it read when it started, so the owner has to relaunch it.
	auto OnActiveSnapshotChanged = [WeakThis]()
	{
		if (const TSharedPtr<SDataflowSnapshotPanel> ShareThis = WeakThis.Pin())
		{
			if (ShareThis->OnSnapshotSetModifiedFn)
			{
				ShareThis->OnSnapshotSetModifiedFn();
			}
		}
	};

	auto IsOwnerAlive = [WeakThis]() { return WeakThis.IsValid(); };

	Builder->Initialize(
		MoveTemp(IsOwnerAlive),
		MoveTemp(GetSnapshotSet),
		MoveTemp(IsEditable),
		MoveTemp(OnPreChange),
		MoveTemp(OnPostChange),
		MoveTemp(OnActiveSnapshotChanged));

	ListContainer->SetContent(Builder->BuildListViewWidget());

	if (SourceText.IsValid())
	{
		const bool bHasOverride = (FDataflowToolNode::GetSnapshotOverrides(GetBoundAsset(), CapturedGuid) != nullptr);
		SourceText->SetText(bHasOverride
			? LOCTEXT("SourceOverride",  "(override on asset)")
			: LOCTEXT("SourceNodeOwned", "(stored on node)"));
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR
