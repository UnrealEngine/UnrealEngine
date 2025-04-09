// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/Extensions/IPlayheadExtension.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"
#include "Widgets/Images/SImage.h"

namespace UE::Sequencer::NavigationTool
{

class FNavigationToolPlayheadColumn;
class INavigationToolView;
class SNavigationToolTreeRow;

/** Widget responsible for showing whether an items range contains the playhead */
class SNavigationToolPlayhead : public SImage
{
public:
	SLATE_BEGIN_ARGS(SNavigationToolPlayhead) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs
		, const TSharedRef<FNavigationToolPlayheadColumn>& InColumn
		, const FNavigationToolItemPtr& InItem
		, const TSharedRef<INavigationToolView>& InView
		, const TSharedRef<SNavigationToolTreeRow>& InRowWidget);

private:
	/** Returns whether the widget is enabled or not */
	virtual bool IsVisibilityWidgetEnabled() const { return true; }

	virtual const FSlateBrush* GetBrush() const;

	virtual FSlateColor GetForegroundColor() const override;
	
	EItemContainsPlayhead GetContainsPlayhead() const;

	TWeakPtr<FNavigationToolPlayheadColumn> WeakColumn;

	FNavigationToolItemWeakPtr WeakItem;

	TWeakPtr<INavigationToolView> WeakView;

	TWeakPtr<SNavigationToolTreeRow> WeakRowWidget;
};

}
