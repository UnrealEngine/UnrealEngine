// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/UniquePtr.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Sequencer::NavigationTool
{

class INavigationToolView;
class SNavigationToolTreeRow;

class SNavigationToolComment : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigationToolComment) {}
	SLATE_END_ARGS()

	virtual ~SNavigationToolComment() override;

	void Construct(const FArguments& InArgs
		, const FNavigationToolItemRef& InItem
		, const TSharedRef<INavigationToolView>& InView
		, const TSharedRef<SNavigationToolTreeRow>& InRowWidget);

private:
	FString GetMetaDataComment() const;

	FText GetCommentText() const;
	void OnCommentTextChanged(const FText& InNewText);
	void OnCommentTextCommitted(const FText& InNewText, const ETextCommit::Type InCommitType);

	FText GetTransactionText() const;

	FNavigationToolItemWeakPtr WeakItem;

	TWeakPtr<INavigationToolView> WeakView;

	TWeakPtr<SNavigationToolTreeRow> WeakRowWidget;
};

}
