// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SNavigationToolTime.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"

namespace UE::Sequencer::NavigationTool
{

class INavigationToolView;
class SNavigationToolTreeRow;

class SNavigationToolLength : public SNavigationToolTime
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
	virtual FName GetStyleName() const override;

	virtual double GetFrameTimeValue() const override;

	virtual FText GetTransactionText() const override;

	virtual TSharedPtr<INumericTypeInterface<double>> GetNumericTypeInterface() const;
};

}
