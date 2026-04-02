// Copyright Epic Games, Inc. All Rights Reserved.

#include "SObjectDetailsView.h"

#include "Brushes/SlateNoResource.h"
#include "Modules/ModuleManager.h"

#include "SlateOptMacros.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

// TraceInsights
#include "Insights/ObjectProfiler/IAssetInfoProvider.h"
#include "Insights/ObjectProfiler/ViewModels/AssetInfoNode.h"
#include "Insights/ObjectProfiler/ViewModels/ObjectNode.h"
#include "Insights/ObjectProfiler/Widgets/SObjectProfilerWindow.h"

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
	void Construct(const FArguments& InArgs, TSharedPtr<FAssetInfoNode> InItem, const TSharedRef<STableViewBase>& InOwnerTableView, TWeakPtr<IAssetInfoProvider> InWeakAssetInfoProvider)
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

		WeakAssetInfoProvider = InWeakAssetInfoProvider;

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
		return Item.IsValid() ? FText::FromString(Item->Actor.Path.GetSubPathString()) : FText::GetEmpty();
	}

	FText GetAssetTooltipText() const
	{
		TSharedPtr<FAssetInfoNode> Item = WeakItem.Pin();
		return Item.IsValid() ? FText::FromString(Item->Actor.Path.GetAssetPathString()) : FText::GetEmpty();
	}

	bool IsBrowseToAssetEnabled() const
	{
		TSharedPtr<FAssetInfoNode> Item = WeakItem.Pin();
		return Item.IsValid() && Item->AssetData.IsValid();
	}

	FReply OnBrowseToAssetClicked()
	{
		auto AssetInfoProvider = WeakAssetInfoProvider.Pin();
		if (AssetInfoProvider)
		{
			TSharedPtr<FAssetInfoNode> Item = WeakItem.Pin();
			if (Item)
			{
				AssetInfoProvider->BrowseToAsset(*Item);
			}
		}
		return FReply::Handled();
	}

	bool IsBrowseToActorEnabled() const
	{
		TSharedPtr<FAssetInfoNode> Item = WeakItem.Pin();
		return Item.IsValid() && Item->Actor.Path.IsValid();
	}

	FReply OnBrowseToActorClicked()
	{
		auto AssetInfoProvider = WeakAssetInfoProvider.Pin();
		if (AssetInfoProvider)
		{
			TSharedPtr<FAssetInfoNode> Item = WeakItem.Pin();
			if (Item)
			{
				AssetInfoProvider->BrowseToActor(*Item);
			}
		}
		return FReply::Handled();
	}

private:
	TWeakPtr<FAssetInfoNode> WeakItem;
	TWeakPtr<IAssetInfoProvider> WeakAssetInfoProvider;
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
void SObjectDetailsView::Construct(const FArguments& InArgs)
{
	SAssignNew(ExternalScrollbar, SScrollBar)
	.AlwaysShowScrollbar(true);

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		.Padding(FMargin(8.0f, 8.0f, 8.0f, 4.0f))
		[
			SNew(STextBlock)
			.Font(FAppStyle::Get().GetFontStyle("Font.Large"))
			.ColorAndOpacity(this, &SObjectDetailsView::GetColorForSelectedObjectName)
			.Text(this, &SObjectDetailsView::GetSelectedObjectName)
			.ToolTipText(this, &SObjectDetailsView::GetSelectedObjectToolTip)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		.Padding(FMargin(8.0f, 0.0f, 8.0f, 4.0f))
		[
			SNew(STextBlock)
			.Text(this, &SObjectDetailsView::GetSelectedObjectSizeText)
			.ToolTipText(this, &SObjectDetailsView::GetSelectedObjectThumbnailToolTip)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		.Padding(FMargin(8.0f, 4.0f, 8.0f, 4.0f))
		[
			SNew(SBox)
			.Visibility(this, &SObjectDetailsView::GetSelectedObjectVisibility)
			.WidthOverride(50.0f)
			.HeightOverride(50.0f)
			.ToolTipText(this, &SObjectDetailsView::GetSelectedObjectThumbnailToolTip)
			[
				SNew(SBorder)
				.BorderBackgroundColor(FSlateColor::UseForeground())
				[
					SNew(SImage)
					.Image(this, &SObjectDetailsView::GetSelectedObjectThumbnail)
				]
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		.Padding(FMargin(8.0f, 12.0f, 8.0f, 4.0f))
		[
			SNew(STextBlock)
			.Visibility(this, &SObjectDetailsView::GetValidationIssuesVisibility)
			//.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
			.Text(LOCTEXT("ValidationIssues", "Issues"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		.Padding(FMargin(8.0f, 4.0f, 8.0f, 4.0f))
		[
			SNew(STextBlock)
			.Visibility(this, &SObjectDetailsView::GetValidationIssuesVisibility)
			.Text(this, &SObjectDetailsView::GetValidationIssuesText)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		.Padding(FMargin(8.0f, 12.0f, 8.0f, 4.0f))
		[
			SNew(STextBlock)
			.Visibility(this, &SObjectDetailsView::GetActorsVisibility)
			//.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
			.Text(LOCTEXT("RefBy", "Referenced by"))
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SHorizontalBox)
			.Visibility(this, &SObjectDetailsView::GetActorsVisibility)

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

TSharedRef<ITableRow> SObjectDetailsView::OnGenerateRow(TSharedPtr<FAssetInfoNode> InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SObjectDetailsViewRow, InItem, OwnerTable, WeakAssetInfoProvider);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectDetailsView::SetObject(TSharedPtr<const FObjectNode> InObjectNode)
{
	SelectedObjectNode = InObjectNode;
	SelectedAssetData = FAssetData();
	SelectedAssetClassName = NAME_None;
	ValidationIssues.Empty();

	AssetEntries.Empty();

	if (InObjectNode.IsValid())
	{
		auto AssetInfoProvider = WeakAssetInfoProvider.Pin();
		if (AssetInfoProvider)
		{
			AssetInfoProvider->GetAssetData(*InObjectNode.Get(), SelectedAssetData);
			TSharedPtr<FObjectNode> ClassNode = InObjectNode->GetClass();
			SelectedAssetClassName = ClassNode ? FName(ClassNode->GetObjectName()) : NAME_None;

			if (SelectedAssetData.IsValid())
			{
				AssetInfoProvider->GetValidationIssues(SelectedAssetData, ValidationIssues);
			}

			const TSet<FActorInfo>& Actors = InObjectNode->GetMatchedActors();
			for (const FActorInfo& Actor : Actors)
			{
				auto Entry = MakeShared<FAssetInfoNode>();
				Entry->Actor = Actor;
				AssetEntries.Add(Entry);
			}
		}
	}

	ListView->RequestListRefresh();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

EVisibility SObjectDetailsView::GetSelectedObjectVisibility() const
{
	return SelectedObjectNode.IsValid() ? EVisibility::Visible : EVisibility::Collapsed;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

EVisibility SObjectDetailsView::GetActorsVisibility() const
{
	return SelectedObjectNode.IsValid() && AssetEntries.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

EVisibility SObjectDetailsView::GetValidationIssuesVisibility() const
{
	return SelectedObjectNode.IsValid() && ValidationIssues.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SObjectDetailsView::GetValidationIssuesText() const
{
	return FText::Join(FText::FromString(TEXT("\n")), ValidationIssues);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FSlateColor SObjectDetailsView::GetColorForSelectedObjectName() const
{
	if (SelectedObjectNode.IsValid())
	{
		return FSlateColor::UseForeground();
	}
	return FSlateColor(EStyleColor::White25);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SObjectDetailsView::GetSelectedObjectName() const
{
	if (SelectedObjectNode.IsValid())
	{
		return FText::FromString(SelectedObjectNode->GetObjectName());
	}
	return LOCTEXT("NoObjectSelected", "No Object Selected");
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SObjectDetailsView::GetSelectedObjectSizeText() const
{
	if (SelectedObjectNode.IsValid())
	{
		return FText::Format(LOCTEXT("SizeFmt", "Size: {0}"), FText::AsMemory(SelectedObjectNode->GetEstimatedMemorySize()));
	}
	return FText::GetEmpty();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SObjectDetailsView::GetSelectedObjectToolTip() const
{
	if (SelectedObjectNode.IsValid())
	{
		return FText::FromString(SelectedObjectNode->GetObjectPath());
	}
	return FText::GetEmpty();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SObjectDetailsView::GetSelectedObjectThumbnailToolTip() const
{
	if (SelectedObjectNode.IsValid())
	{
		TUtf8StringBuilder<1024> Str;
		Str.Append(SelectedObjectNode->GetObjectName());
		Str.Append("\nId: ");
		Str.Appendf("%u", SelectedObjectNode->GetObjectId());
		if (TSharedPtr<FObjectNode> ClassNode = SelectedObjectNode->GetClass())
		{
			Str.Append("\nClass: ");
			Str.Append(ClassNode->GetObjectName());
		}
		if (TSharedPtr<FObjectNode> OuterNode = SelectedObjectNode->GetOuter())
		{
			Str.Append("\nOuter: ");
			Str.Append(OuterNode->GetObjectName());
		}
		if (SelectedObjectNode->GetSystemMemorySize() > 0)
		{
			Str.Appendf("\nEstimated System Memory: %.2f MiB", double(SelectedObjectNode->GetSystemMemorySize()) / (1024.0 * 1024.0));
		}
		if (SelectedObjectNode->GetVideoMemorySize() > 0)
		{
			Str.Appendf("\nEstimated Video Memory: %.2f MiB", double(SelectedObjectNode->GetVideoMemorySize()) / (1024.0 * 1024.0));
		}
		return FText::FromString(Str.ToString());
	}
	return FText::GetEmpty();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FSlateBrush* SObjectDetailsView::GetSelectedObjectThumbnail() const
{
	if (SelectedObjectNode.IsValid() &&
		SelectedAssetData.IsValid() &&
		SelectedAssetClassName != NAME_None)
	{
		auto AssetInfoProvider = WeakAssetInfoProvider.Pin();
		if (AssetInfoProvider)
		{
			return AssetInfoProvider->GetThumbnail(SelectedAssetData, SelectedAssetClassName);
		}
	}
	return nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
