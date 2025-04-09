// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/NavigationToolDefines.h"
#include "Widgets/Images/SImage.h"

namespace UE::Sequencer::NavigationTool
{

class FNavigationToolRevisionControlColumn;
class INavigationToolView;
class SNavigationToolTreeRow;

class SNavigationToolRevisionControl : public SImage
{
public:
	SLATE_BEGIN_ARGS(SNavigationToolRevisionControl) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs
		, const TSharedRef<FNavigationToolRevisionControlColumn>& InColumn
		, const FNavigationToolItemPtr& InItem
		, const TSharedRef<INavigationToolView>& InView
		, const TSharedRef<SNavigationToolTreeRow>& InRowWidget);

private:
	virtual FSlateColor GetForegroundColor() const override;
	
	virtual const FSlateBrush* GetBrush() const;
	virtual FText GetToolTipText() const;

	TWeakPtr<FNavigationToolRevisionControlColumn> WeakColumn;

	FNavigationToolItemWeakPtr WeakItem;

	TWeakPtr<INavigationToolView> WeakView;

	TWeakPtr<SNavigationToolTreeRow> WeakRowWidget;
};

}
