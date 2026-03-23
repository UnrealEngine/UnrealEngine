// Copyright Epic Games, Inc. All Rights Reserved.

#include "SObjectDetailsView.h"

#include "Brushes/SlateNoResource.h"
#include "Modules/ModuleManager.h"
#if WITH_EDITOR
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "UnrealEdGlobals.h"
#include "Editor/EditorEngine.h"
#include "Editor/UnrealEdEngine.h"

extern UNREALED_API class UEditorEngine* GEditor;

#endif
#include "SlateOptMacros.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

// TraceInsights
#include "Insights/ObjectProfiler/ViewModels/AssetInfoNode.h"
#include "SMemoryView.h"

#define LOCTEXT_NAMESPACE "UE::Insights::ObjectProfiler::SObjectDetailsView"

namespace UE::Insights::ObjectProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// SObjectDetailsViewRow
////////////////////////////////////////////////////////////////////////////////////////////////////

class SObjectDetailsViewRow : public STableRow<TSharedPtr<FAssetInfoNode>>
{
	SLATE_BEGIN_ARGS(SObjectDetailsViewRow) {}
	SLATE_END_ARGS()

public:
	void Construct(const FArguments& InArgs, TSharedPtr<FAssetInfoNode> InItem, const TSharedRef<STableViewBase>& InOwnerTableView)
	{
		static const FSlateNoResource NoBrush;
		static const FTableRowStyle NoBackgroundRowStyle = FTableRowStyle()
			.SetEvenRowBackgroundBrush(NoBrush)
			.SetEvenRowBackgroundHoveredBrush(NoBrush)
			.SetOddRowBackgroundBrush(NoBrush)
			.SetOddRowBackgroundHoveredBrush(NoBrush)
			.SetSelectorFocusedBrush(NoBrush)
			.SetActiveBrush(NoBrush)
			.SetActiveHoveredBrush(NoBrush)
			.SetInactiveBrush(NoBrush)
			.SetInactiveHoveredBrush(NoBrush);

		WeakItem = MoveTemp(InItem);
		STableRow<TSharedPtr<FAssetInfoNode>>::Construct(
			STableRow<TSharedPtr<FAssetInfoNode>>::FArguments()
			.Style(&NoBackgroundRowStyle)
			.Content()
			[
				SNew(SBox)
				.Padding(FMargin(4.0f, 3.0f))
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &SObjectDetailsViewRow::GetAssetNameText)
						.ToolTipText(this, &SObjectDetailsViewRow::GetAssetTooltipText)
					]

					//+ SHorizontalBox::Slot()
					//.AutoWidth()
					//.VAlign(VAlign_Center)
					//.Padding(4.0f, 0.0f, 0.0f, 0.0f)
					//[
					//	SNew(SButton)
					//	.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					//	.ToolTipText(LOCTEXT("BrowseToAssetTooltip", "Browse to asset in Content Browser"))
					//	.OnClicked(this, &SObjectDetailsViewRow::OnBrowseToAssetClicked)
					//	.IsEnabled(this, &SObjectDetailsViewRow::IsBrowseToAssetEnabled)
					//	[
					//		SNew(SImage)
					//		.Image(FAppStyle::Get().GetBrush("Icons.BrowseContent"))
					//	]
					//]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "SimpleButton")
						.ToolTipText(LOCTEXT("BrowseToActorTooltip", "Browse to Actor"))
						.OnClicked(this, &SObjectDetailsViewRow::OnBrowseToActorClicked)
						.IsEnabled(this, &SObjectDetailsViewRow::IsBrowseToActorEnabled)
						[
							SNew(SImage)
							.Image(FAppStyle::Get().GetBrush("Icons.BrowseContent"))
						]
					]
				]
			],
			InOwnerTableView);
	}

private:
	FText GetAssetNameText() const
	{
		TSharedPtr<FAssetInfoNode> Item = WeakItem.Pin();
		return Item.IsValid() ? FText::FromString(Item->ActorPath.GetSubPathString()) : FText::GetEmpty();
	}

	FText GetAssetTooltipText() const
	{
		TSharedPtr<FAssetInfoNode> Item = WeakItem.Pin();
		return Item.IsValid() ? FText::FromString(Item->ActorPath.GetAssetPathString()) : FText::GetEmpty();
	}

	bool IsBrowseToAssetEnabled() const
	{
		TSharedPtr<FAssetInfoNode> Item = WeakItem.Pin();
		return Item.IsValid() && Item->AssetData.IsValid();
	}

	FReply OnBrowseToAssetClicked()
	{
#if WITH_EDITOR
		TSharedPtr<FAssetInfoNode> Item = WeakItem.Pin();
		if (Item.IsValid() && Item->AssetData.IsValid())
		{
			if (FContentBrowserModule* ContentBrowserModule = FModuleManager::GetModulePtr<FContentBrowserModule>("ContentBrowser"))
			{
				ContentBrowserModule->Get().SyncBrowserToAssets({ Item->AssetData });
			}
		}
#endif
		return FReply::Handled();
	}

	bool IsBrowseToActorEnabled() const
	{
		TSharedPtr<FAssetInfoNode> Item = WeakItem.Pin();
		return Item.IsValid() && Item->ActorPath.IsValid();
	}

	FReply OnBrowseToActorClicked()
	{
#if WITH_EDITOR
		TSharedPtr<FAssetInfoNode> Item = WeakItem.Pin();
		if (Item.IsValid() && Item->ActorPath.IsValid())
		{
			UObject* Obj = Item->ActorPath.ResolveObject();
			if (!Obj)
			{
				Obj = Item->ActorPath.TryLoad();
			}
			if (AActor* AsActor = Cast<AActor>(Obj))
			{
				GEditor->SelectNone(false, true);
				GEditor->SelectActor(AsActor, /*InSelected=*/true, /*bNotify=*/false, /*bSelectEvenIfHidden=*/true);
				GEditor->NoteSelectionChange();
				GEditor->MoveViewportCamerasToActor(*AsActor, false);
				GUnrealEd->ShowActorProperties();
				GUnrealEd->UpdateFloatingPropertyWindows();
			}
		}
#endif
		return FReply::Handled();
	}

private:
	TWeakPtr<FAssetInfoNode> WeakItem;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
// SObjectDetailsView
////////////////////////////////////////////////////////////////////////////////////////////////////

SObjectDetailsView::SObjectDetailsView()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

SObjectDetailsView::~SObjectDetailsView()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
void SObjectDetailsView::Construct(const FArguments& InArgs, TWeakPtr<SMemoryView> MemoryView)
{
	ParentMemoryView = MemoryView;

	SAssignNew(ExternalScrollbar, SScrollBar)
	.AlwaysShowScrollbar(true);

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(FMargin(0.0f, 4.0f))
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ObjectDetailsTitle", "Object Details"))
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(0.0f)
			.VAlign(VAlign_Fill)
			[
				SAssignNew(ListView, SListView<TSharedPtr<FAssetInfoNode>>)
				.ExternalScrollbar(ExternalScrollbar)
				.SelectionMode(ESelectionMode::Single)
				.ListItemsSource(&AssetEntries)
				.OnGenerateRow(this, &SObjectDetailsView::OnGenerateRow)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f)
			[
				ExternalScrollbar.ToSharedRef()
			]
		]
	];
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectDetailsView::SetMatchedAssets(const FAssetData& AssetData)
{
	AssetEntries.Empty();

	if (AssetData.IsValid())
	{
		auto MemoryView = ParentMemoryView.Pin();
		if (MemoryView)
		{
			if (MemoryView->GetActorsDelegate.IsBound())
			{
				TArray<FSoftObjectPath> Actors;
				MemoryView->GetActorsDelegate.Execute(AssetData, Actors);

				for (auto Actor : Actors)
				{
					auto Entry = MakeShared<FAssetInfoNode>();
					Entry->ActorPath = Actor;
					AssetEntries.Add(Entry);
				}
			}
		}
	}

	ListView->RequestListRefresh();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<ITableRow> SObjectDetailsView::OnGenerateRow(TSharedPtr<FAssetInfoNode> InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SObjectDetailsViewRow, InItem, OwnerTable);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
