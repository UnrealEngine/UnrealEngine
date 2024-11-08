// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldBookmark/Browser/BookmarkTableRow.h"

#include "AssetToolsModule.h"
#include "AssetViewUtils.h"
#include "Modules/ModuleManager.h"
#include "WorldBookmark/Browser/Columns.h"
#include "WorldBookmark/Browser/Icons.h"
#include "WorldBookmark/WorldBookmark.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "WorldBookmarkBrowser"

void FWorldBookmarkTableRow::Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable, FWorldBookmarkTreeItemRef InItem)
{
	WeakWorldBookmarkTreeItem = InItem;	
	SMultiColumnTableRow<FWorldBookmarkTreeItemPtr>::Construct(InArgs, OwnerTable);
}

TSharedRef<SWidget> FWorldBookmarkTableRow::GenerateWidgetForColumn(const FName& ColumnName)
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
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
			TSharedPtr<SInlineEditableTextBlock> InlineEditableTextBlock;

			TSharedRef<SWidget> LabelWidget =
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.Padding(10, 5, 0, 0)
				.AutoHeight()
				[
					SAssignNew(InlineEditableTextBlock, SInlineEditableTextBlock)
						.Text(FText::FromName(WorldBookmarkTreeItem->BookmarkAsset.AssetName))
						.OnVerifyTextChanged(this, &FWorldBookmarkTableRow::OnLabelTextVerifyChanged)
						.OnTextCommitted(this, &FWorldBookmarkTableRow::OnLabelTextCommitted)
						.OnEnterEditingMode(this, &FWorldBookmarkTableRow::OnEnterEditingMode)
						.OnExitEditingMode(this, &FWorldBookmarkTableRow::OnExitEditingMode)
						.IsSelected(this, &FWorldBookmarkTableRow::IsSelected)
				]
				+ SVerticalBox::Slot()
				.Padding(10, 0, 0, 5)
				.AutoHeight()
				[
					SNew(STextBlock)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Text(this, &FWorldBookmarkTableRow::GetLastAccessedText)
				];

			WorldBookmarkTreeItem->OnRenameRequested.BindSP(InlineEditableTextBlock.Get(), &SInlineEditableTextBlock::EnterEditingMode);

			return LabelWidget;
		}
		else if (ColumnName == WorldBookmarkBrowserColumn::World.Id)
		{
			return SNew(SBox)
				.Padding(2.0f)
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
						.Text(this, &FWorldBookmarkTableRow::GetWorldNameText)
				];
		}
	}

	return SNullWidget::NullWidget;
}

static FSoftObjectPath GetBookmarkObjectPath(FWorldBookmarkTreeItemPtr InWorldBookmarkTreeItem)
{
	return InWorldBookmarkTreeItem->BookmarkAsset.GetSoftObjectPath();
}

static FSoftObjectPath GetRenamedBookmarkObjectPath(FWorldBookmarkTreeItemPtr InWorldBookmarkTreeItem, const FText& InNewAssetName)
{
	const FString PackagePath = InWorldBookmarkTreeItem->BookmarkAsset.PackagePath.ToString();
	const FString NewObjectPath = FString::Format(TEXT("{0}/{1}.{1}"), { *PackagePath, *InNewAssetName.ToString() });
	return FSoftObjectPath(NewObjectPath);
}

bool FWorldBookmarkTableRow::OnLabelTextVerifyChanged(const FText& InNewText, FText& OutErrorMessage)
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
	{
		const FSoftObjectPath NewObjectPath = GetRenamedBookmarkObjectPath(WorldBookmarkTreeItem, InNewText);
		return AssetViewUtils::IsValidObjectPathForCreate(NewObjectPath.ToString(), OutErrorMessage);
	}

	return false;
}

void FWorldBookmarkTableRow::OnLabelTextCommitted(const FText& InNewText, ETextCommit::Type InTextCommit)
{
	FText ErrorMessage;
	if (OnLabelTextVerifyChanged(InNewText, ErrorMessage))
	{
		if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
		{
			FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools");

			TArray<FAssetRenameData> AssetsAndNames;
			const FSoftObjectPath OldObjectPath = GetBookmarkObjectPath(WorldBookmarkTreeItem);
			const FSoftObjectPath NewObjectPath = GetRenamedBookmarkObjectPath(WorldBookmarkTreeItem, InNewText);
			new (AssetsAndNames) FAssetRenameData(OldObjectPath, NewObjectPath);

			AssetToolsModule.Get().RenameAssetsWithDialog(AssetsAndNames);
		}
	}
}

void FWorldBookmarkTableRow::OnEnterEditingMode()
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
	{
		WorldBookmarkTreeItem->bInEditingMode = true;
	}
}

void FWorldBookmarkTableRow::OnExitEditingMode()
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
	{
		WorldBookmarkTreeItem->bInEditingMode = false;
	}
}

FText FWorldBookmarkTableRow::GetLastAccessedText() const
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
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
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
	{
		return FText::FromString(WorldBookmarkTreeItem->GetBookmarkWorld().GetAssetName());
	}

	return FText();
}

#undef LOCTEXT_NAMESPACE
