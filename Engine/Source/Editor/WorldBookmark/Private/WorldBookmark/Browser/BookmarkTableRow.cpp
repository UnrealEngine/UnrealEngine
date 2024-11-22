// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldBookmark/Browser/BookmarkTableRow.h"
#include "WorldBookmark/Browser/Columns.h"
#include "WorldBookmark/Browser/CommonTableRow.h"
#include "WorldBookmark/Browser/Icons.h"
#include "WorldBookmark/Browser/Settings.h"
#include "WorldBookmark/WorldBookmark.h"

#include "AssetToolsModule.h"
#include "AssetViewUtils.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "WorldBookmarkBrowser"

void FWorldBookmarkTableRow::Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable, FWorldBookmarkTreeItemRef InItem)
{
	WeakTreeItem = InItem;
	SMultiColumnTableRow<FWorldBookmarkTreeItemPtr>::Construct(
		STableRow::FArguments(InArgs)
		.OnDragDetected(this, &FWorldBookmarkTableRowBase::OnRowDragDetected),
		OwnerTable);
}

TSharedRef<SWidget> FWorldBookmarkTableRow::GenerateWidgetForColumn(const FName& ColumnName)
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = GetTreeItem())
	{
		if (ColumnName == WorldBookmarkBrowserColumn::Favorite.Id)
		{
			if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(WorldBookmarkTreeItem->BookmarkAsset.GetAsset()))
			{
				if (WorldBookmark->GetIsUserFavorite())
				{
					return CreateIconWidget(GetFavoriteWorldBookmarkIcon(true));
				}
			}
		}
		else if (ColumnName == WorldBookmarkBrowserColumn::RecentlyUsed.Id)
		{
			if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(WorldBookmarkTreeItem->BookmarkAsset.GetAsset()))
			{
				FTimespan LastLoaded = FDateTime::UtcNow() - WorldBookmark->GetUserLastLoadedTimeStampUTC();
				if (LastLoaded < FTimespan::FromDays(14))
				{
					return CreateIconWidget(GetRecentlyUsedWorldBookmarkIcon());
				}
			}
		}
		else if (ColumnName == WorldBookmarkBrowserColumn::Label.Id)
		{
			if (UWorldBookmarkBrowserSettings::IsViewMode(EWorldBookmarkBrowserViewMode::TreeView))
			{
				return GenerateLabelForTreeView();
			}
			else
			{
				return GenerateLabelForListView();
			}
		}
		else if (ColumnName == WorldBookmarkBrowserColumn::World.Id)
		{
			return SNew(SBox)
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
						.Text(this, &FWorldBookmarkTableRow::GetWorldNameText)
				];
		}
		else if (ColumnName == WorldBookmarkBrowserColumn::Category.Id)
		{
			return SNew(SBox)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(SColorBlock)
						.Color(this, &FWorldBookmarkTableRow::GetCategoryColor)
						.ToolTipText(this, &FWorldBookmarkTableRow::GetCategoryText)
						.CornerRadius(FVector4(4.0f, 4.0f, 4.0f, 4.0f))
				];
		}
	}

	return SNullWidget::NullWidget;
}

TSharedRef<SWidget> FWorldBookmarkTableRow::GenerateLabelForTreeView()
{
	return CreateTreeLabelWidget(SharedThis(this));
}

TSharedRef<SWidget> FWorldBookmarkTableRow::GenerateLabelForListView()
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(10, 5, 0, 0)
		.AutoHeight()
		[
			CreateEditableLabelWidget(SharedThis(this))
		]
		+ SVerticalBox::Slot()
		.Padding(10, 0, 0, 5)
		.AutoHeight()
		[
			SNew(STextBlock)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(this, &FWorldBookmarkTableRow::GetLastAccessedText)
		];
}

FText FWorldBookmarkTableRow::GetLastAccessedText() const
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = GetTreeItem())
	{
		if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(WorldBookmarkTreeItem->BookmarkAsset.GetAsset()))
		{
			FDateTime LastLoadedUTC = WorldBookmark->GetUserLastLoadedTimeStampUTC();

			if (LastLoadedUTC != FDateTime::MinValue())
			{
				FTimespan UTCOffset = FDateTime::UtcNow() - FDateTime::Now();
				uint64 AdjustedTicks = LastLoadedUTC.GetTicks() - UTCOffset.GetTicks();
				FDateTime LastLoadedLocal = FDateTime(AdjustedTicks);

				return FText::Format(LOCTEXT("LastAccessedDateTime", "Last accessed {0}"), FText::AsDateTime(LastLoadedUTC, TEXT("%Y-%m-%d %H:%M")));
			}
		}
	}

	return FText();
}

FText FWorldBookmarkTableRow::GetWorldNameText() const
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = GetTreeItem())
	{
		return FText::FromString(WorldBookmarkTreeItem->GetBookmarkWorld().GetAssetName());
	}

	return FText();
}

FLinearColor FWorldBookmarkTableRow::GetCategoryColor() const
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = GetTreeItem())
	{
		if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(WorldBookmarkTreeItem->BookmarkAsset.GetAsset()))
		{
			if (WorldBookmark->GetBookmarkCategory().Name != NAME_None)
			{
				return WorldBookmark->GetBookmarkCategory().Color;
			}
		}
	}

	return FLinearColor::Transparent;
}

FText FWorldBookmarkTableRow::GetCategoryText() const
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = GetTreeItem())
	{
		if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(WorldBookmarkTreeItem->BookmarkAsset.GetAsset()))
		{
			return FText::FromName(WorldBookmark->GetBookmarkCategory().Name);
		}
	}

	return FText();
}

FSlateColor FWorldBookmarkTableRow::GetIconColor() const
{
	FLinearColor IconColor = GetCategoryColor();
	
	return IconColor == FLinearColor::Transparent ? FSlateColor::UseForeground() : IconColor;
}

#undef LOCTEXT_NAMESPACE
