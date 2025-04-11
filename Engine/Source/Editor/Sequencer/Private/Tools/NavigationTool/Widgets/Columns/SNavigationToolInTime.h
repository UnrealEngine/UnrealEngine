// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SNavigationToolTime.h"
#include "Templates/UniquePtr.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"

namespace UE::Sequencer::NavigationTool
{

class IInTimeExtension;
class INavigationToolView;
class SNavigationToolTreeRow;

class SNavigationToolInTime : public SNavigationToolTime
{
public:
	SLATE_BEGIN_ARGS(SNavigationToolInTime) {}
	SLATE_END_ARGS()

	virtual ~SNavigationToolInTime() override {}

	void Construct(const FArguments& InArgs
		, const FNavigationToolItemPtr& InItem
		, const TSharedRef<INavigationToolView>& InView
		, const TSharedRef<SNavigationToolTreeRow>& InRowWidget);

private:
	IInTimeExtension* GetInTimeExtension() const;

	virtual FName GetStyleName() const override;

	virtual int32 GetFrameTimeValue() const override;

	virtual void OnFrameTimeValueCommitted(const int32 InNewValue, const ETextCommit::Type InCommitType) override;

	virtual FText GetTransactionText() const override;
};

}
