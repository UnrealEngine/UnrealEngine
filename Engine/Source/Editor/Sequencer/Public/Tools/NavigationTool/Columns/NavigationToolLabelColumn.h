// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/Columns/NavigationToolColumn.h"

namespace UE::Sequencer::NavigationTool
{

class INavigationToolView;

class FNavigationToolLabelColumn : public FNavigationToolColumn
{
public:
	UE_NAVIGATIONTOOL_INHERITS(FNavigationToolLabelColumn, FNavigationToolColumn);

protected:
	//~ Begin INavigationToolColumn
	SEQUENCER_API virtual FText GetColumnDisplayNameText() const override;
	SEQUENCER_API virtual const FSlateBrush* GetIconBrush() const override;
	SEQUENCER_API virtual SHeaderRow::FColumn::FArguments ConstructHeaderRowColumn(const TSharedRef<INavigationToolView>& InToolView, const float InFillSize) override;
	virtual float GetFillWidth() const override { return 10.f; }
	virtual bool CanHideColumn(const FName InColumnId) const override { return false; }
	SEQUENCER_API virtual TSharedRef<SWidget> ConstructRowWidget(const FNavigationToolItemPtr& InItem
		, const TSharedRef<INavigationToolView>& InToolView
		, const TSharedRef<SNavigationToolTreeRow>& InRow) override;
	//~ End INavigationToolColumn
};

}
