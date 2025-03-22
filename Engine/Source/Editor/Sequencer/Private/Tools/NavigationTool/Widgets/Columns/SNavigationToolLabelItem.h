// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateTypes.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"
#include "Widgets/SCompoundWidget.h"

class SInlineEditableTextBlock;

namespace UE::Sequencer::NavigationTool
{

class FNavigationToolItem;
class FNavigationTool;
class INavigationToolView;
class SNavigationToolView;
class SNavigationToolTreeRow;

class SNavigationToolLabelItem : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigationToolLabelItem) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs
		, const FNavigationToolItemPtr& InItem
		, const TSharedRef<SNavigationToolTreeRow>& InRowWidget);

	bool IsReadOnly() const;

	bool IsItemEnabled() const;

	FText GetItemText() const;

	bool OnVerifyItemLabelChanged(const FText& InLabel, FText& OutErrorMessage);

	void OnLabelTextCommitted(const FText& InLabel, ETextCommit::Type InCommitInfo);
	void RenameItem(const FText& InLabel);

	void OnRenameAction(ENavigationToolRenameAction InRenameAction, const TSharedPtr<INavigationToolView>& InToolView) const;

	void OnEnterEditingMode();
	void OnExitEditingMode();

	virtual const FInlineEditableTextBlockStyle* GetTextBlockStyle() const;

private:
	FNavigationToolItemWeakPtr WeakItem;

	TWeakPtr<INavigationToolView> WeakView;

	TSharedPtr<SInlineEditableTextBlock> InlineTextBlock;

	bool bInEditingMode = false;
};

}
