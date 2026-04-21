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

#if WITH_EDITOR
#include "GameFramework/Actor.h"
#endif

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/BaseTreeNode.h"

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
		bActorNameCached = false;
		CachedActorName = FText::GetEmpty();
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
		if (!bActorNameCached)
		{
			TSharedPtr<FAssetInfoNode> Item = WeakItem.Pin();
			if (Item.IsValid())
			{
				bActorNameCached = true;
				FString Name;
#if WITH_EDITOR
				if (UObject* Obj = Item->Actor.Path.ResolveObject())
				{
					if (AActor* Actor = Cast<AActor>(Obj))
					{
						Name = Actor->GetActorLabel();
					}
				}
#endif // WITH_EDITOR
				if (Name.IsEmpty())
				{
					// Fallback: strip "PersistentLevel." prefix from sub-path.
					FString SubPath = Item->Actor.Path.GetSubPathString();
					int32 LastDotIndex;
					if (SubPath.FindLastChar(TEXT('.'), LastDotIndex))
					{
						Name = SubPath.Mid(LastDotIndex + 1);
					}
					else
					{
						Name = MoveTemp(SubPath);
					}
				}
				CachedActorName = FText::FromString(MoveTemp(Name));
			}
		}
		return CachedActorName;
	}

	FText GetAssetTooltipText() const
	{
		TSharedPtr<FAssetInfoNode> Item = WeakItem.Pin();
		if (!Item.IsValid())
		{
			return FText::GetEmpty();
		}

		const FString SubPath = Item->Actor.Path.GetSubPathString();
		const FString Path = SubPath.IsEmpty()
			? Item->Actor.Path.GetAssetPathString()
			: Item->Actor.Path.GetAssetPathString() + TEXT(".") + SubPath;
		return FText::FromString(Path);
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
	mutable bool bActorNameCached = false;
	mutable FText CachedActorName;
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
		.Padding(FMargin(8.0f, 8.0f, 8.0f, 4.0f))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("Font.Large"))
					.ColorAndOpacity(this, &SObjectDetailsView::GetTitleColor)
					.Text(this, &SObjectDetailsView::GetTitleText)
					.ToolTipText(this, &SObjectDetailsView::GetTitleToolTipText)
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(this, &SObjectDetailsView::GetSubTitleText)
					.ToolTipText(this, &SObjectDetailsView::GetSubTitleToolTipText)
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(8.0f, 0.0f, 0.0f, 0.0f))
			[
				SNew(SBox)
				.Visibility(this, &SObjectDetailsView::GetThumbnailVisibility)
				.WidthOverride(50.0f)
				.HeightOverride(50.0f)
				.ToolTipText(this, &SObjectDetailsView::GetThumbnailToolTipText)
				[
					SNew(SBorder)
					.BorderBackgroundColor(FSlateColor::UseForeground())
					[
						SNew(SImage)
						.Image(this, &SObjectDetailsView::GetThumbnail)
					]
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

FText SObjectDetailsView::GetSelectedObjectDetailedToolTip() const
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

FSlateColor SObjectDetailsView::GetTitleColor() const
{
	if (SelectedObjectNode.IsValid())
	{
		return FSlateColor::UseForeground();
	}

	if (SelectedNodes.Num() > 0)
	{
		return FSlateColor(EStyleColor::AccentFolder);
	}

	return FSlateColor(EStyleColor::White25);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SObjectDetailsView::GetTitleText() const
{
	if (SelectedObjectNode.IsValid())
	{
		return FText::FromString(SelectedObjectNode->GetObjectName());
	}

	if (SelectedNodes.Num() > 0)
	{
		return FText::Format(LOCTEXT("MultipleItemsSelected", "{0} {0}|plural(one=Node,other=Nodes) Selected ({1} {1}|plural(one=Object,other=Objects))"),
			FText::AsNumber(SelectedNodes.Num()),
			FText::AsNumber(SelectedObjectNodes.Num()));
	}

	return LOCTEXT("NoObjectSelected", "No Object Selected");
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SObjectDetailsView::GetTitleToolTipText() const
{
	if (SelectedObjectNode.IsValid())
	{
		return FText::FromString(SelectedObjectNode->GetObjectPath());
	}

	return FText::GetEmpty();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SObjectDetailsView::GetSubTitleText() const
{
	if (SelectedObjectNodes.Num() > 0)
	{
		uint64 TotalEstimatedMemorySize = 0;
		for (const TSharedPtr<FObjectNode>& Node : SelectedObjectNodes)
		{
			TotalEstimatedMemorySize += Node->GetEstimatedMemorySize();
		}
		return FText::Format(LOCTEXT("SizeFmt", "Size: {0}"), FText::AsMemory(TotalEstimatedMemorySize));
	}
	return FText::GetEmpty();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SObjectDetailsView::GetSubTitleToolTipText() const
{
	return GetSelectedObjectDetailedToolTip();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

EVisibility SObjectDetailsView::GetThumbnailVisibility() const
{
	return SelectedObjectNode.IsValid() ? EVisibility::Visible : EVisibility::Collapsed;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SObjectDetailsView::GetThumbnailToolTipText() const
{
	return GetSelectedObjectDetailedToolTip();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FSlateBrush* SObjectDetailsView::GetThumbnail() const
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

EVisibility SObjectDetailsView::GetValidationIssuesVisibility() const
{
	return ValidationIssues.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SObjectDetailsView::GetValidationIssuesText() const
{
	return FText::Join(FText::FromString(TEXT("\n")), ValidationIssues);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

EVisibility SObjectDetailsView::GetActorsVisibility() const
{
	return AssetEntries.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectDetailsView::SetSelectedNodes(const TArray<TSharedPtr<FTableTreeNode>>& InSelectedNodes)
{
	SelectedNodes = InSelectedNodes;
	SelectedObjectNodes.Reset();

	SelectedObjectNode = nullptr;
	SelectedAssetData = FAssetData();
	SelectedAssetClassName = NAME_None;
	ValidationIssues.Reset();
	UniqueActors.Reset();
	AssetEntries.Reset();

	for (const TSharedPtr<FTableTreeNode>& SelectedNode : SelectedNodes)
	{
		GatherObjectNodesRec(SelectedNode);
	}

	if (SelectedObjectNodes.Num() == 1)
	{
		SelectedObjectNode = SelectedObjectNodes[0];

		TSharedPtr<FObjectNode> ClassNode = SelectedObjectNode->GetClass();
		SelectedAssetClassName = ClassNode ? FName(ClassNode->GetObjectName()) : NAME_None;

	}
	else if (SelectedObjectNodes.Num() > 1)
	{
		// Reset AssetData if multiple objects are selected.
		SelectedAssetData = FAssetData();
	}

	ListView->RequestListRefresh();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectDetailsView::GatherObjectNodesRec(TSharedPtr<FBaseTreeNode> Node)
{
	if (Node->Is<FObjectNode>())
	{
		TSharedPtr<FObjectNode> ObjectNode = StaticCastSharedPtr<FObjectNode>(Node);
		AddObjectNode(ObjectNode);
	}

	for (FBaseTreeNodePtr ChildPtr : Node->GetChildren())
	{
		GatherObjectNodesRec(ChildPtr);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectDetailsView::AddObjectNode(TSharedPtr<FObjectNode> InObjectNode)
{
	SelectedObjectNodes.Add(InObjectNode);

	auto AssetInfoProvider = WeakAssetInfoProvider.Pin();
	if (!AssetInfoProvider)
	{
		return;
	}

	AssetInfoProvider->GetAssetData(*InObjectNode.Get(), SelectedAssetData);

	if (SelectedAssetData.IsValid())
	{
		AssetInfoProvider->GetValidationIssues(SelectedAssetData, ValidationIssues);
	}

	const TSet<FActorInfo>& Actors = InObjectNode->GetMatchedActors();
	for (const FActorInfo& Actor : Actors)
	{
		if (!UniqueActors.Contains(Actor))
		{
			UniqueActors.Add(Actor);

			auto Entry = MakeShared<FAssetInfoNode>();
			Entry->Actor = Actor;
			AssetEntries.Add(Entry);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
