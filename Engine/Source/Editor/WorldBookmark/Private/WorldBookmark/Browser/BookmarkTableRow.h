// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/SListView.h"
#include "WorldBookmark/Browser/BookmarkTreeItem.h"

class SWidget;

class FWorldBookmarkTableRow : public SMultiColumnTableRow<FWorldBookmarkTreeItemPtr>
{
public:
	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable, FWorldBookmarkTreeItemRef InItem);

private:
	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override;

	FText GetLastAccessedText() const;
	FText GetWorldNameText() const;

	bool OnLabelTextVerifyChanged(const FText& InNewText, FText& OutErrorMessage);
	void OnLabelTextCommitted(const FText& NewText, ETextCommit::Type InTextCommit);
	void OnEnterEditingMode();
	void OnExitEditingMode();

private:
	TWeakPtr<FWorldBookmarkTreeItem> WeakWorldBookmarkTreeItem;
};
