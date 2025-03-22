// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/NavigationToolDefines.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Sequencer::NavigationTool
{

class INavigationToolView;
class SNavigationToolTreeRow;

class SNavigationToolLength : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigationToolLength) {}
	SLATE_END_ARGS()

	virtual ~SNavigationToolLength() override {}

	void Construct(const FArguments& InArgs
		, const FNavigationToolItemPtr& InItem
		, const TSharedRef<INavigationToolView>& InView
		, const TSharedRef<SNavigationToolTreeRow>& InRowWidget);

private:
	int32 GetLengthValue() const;

	FNavigationToolItemWeakPtr WeakItem;

	TWeakPtr<INavigationToolView> WeakView;

	TWeakPtr<SNavigationToolTreeRow> WeakRowWidget;
};

}
