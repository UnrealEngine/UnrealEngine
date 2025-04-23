// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/Columns/NavigationToolColumn.h"

namespace UE::Sequencer::NavigationTool
{

class INavigationToolView;

class FNavigationToolDeactiveStateColumn : public FNavigationToolColumn
{
public:
	UE_NAVIGATIONTOOL_INHERITS(FNavigationToolDeactiveStateColumn, FNavigationToolColumn);

	static FName StaticColumnId() { return TEXT("DeactiveState"); }

protected:
	//~ Begin INavigationToolColumn
	virtual FName GetColumnId() const override { return StaticColumnId(); }
	SEQUENCER_API virtual FText GetColumnDisplayNameText() const override;
	SEQUENCER_API virtual const FSlateBrush* GetIconBrush() const override;
	SEQUENCER_API virtual SHeaderRow::FColumn::FArguments ConstructHeaderRowColumn(const TSharedRef<INavigationToolView>& InToolView, const float InFillSize) override;
	virtual bool ShouldShowColumnByDefault() const override { return true; }
	SEQUENCER_API virtual TSharedRef<SWidget> ConstructRowWidget(const FNavigationToolItemRef& InItem
		, const TSharedRef<INavigationToolView>& InToolView
		, const TSharedRef<SNavigationToolTreeRow>& InRow) override;
	//~ End INavigationToolColumn
};

}

