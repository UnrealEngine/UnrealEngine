// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SNavigationToolTime.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"

namespace UE::Sequencer::NavigationTool
{

class INavigationToolView;
class SNavigationToolTreeRow;

class SNavigationToolStartFrameOffset : public SNavigationToolTime
{
public:
	SLATE_BEGIN_ARGS(SNavigationToolStartFrameOffset) {}
	SLATE_END_ARGS()

	virtual ~SNavigationToolStartFrameOffset() override {}

	void Construct(const FArguments& InArgs
		, const FNavigationToolItemPtr& InItem
		, const TSharedRef<INavigationToolView>& InView
		, const TSharedRef<SNavigationToolTreeRow>& InRowWidget);

private:
	virtual FName GetStyleName() const override;

	virtual double GetFrameTimeValue() const override;

	virtual void OnFrameTimeValueCommitted(const double InNewValue, const ETextCommit::Type InCommitType) override;

	virtual FText GetTransactionText() const override;
};

}
