// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SNavigationToolTime.h"
#include "Templates/UniquePtr.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"

namespace UE::Sequencer::NavigationTool
{

class IOutTimeExtension;
class INavigationToolView;
class SNavigationToolTreeRow;

class SNavigationToolOutTime : public SNavigationToolTime
{
public:
	SLATE_BEGIN_ARGS(SNavigationToolOutTime) {}
	SLATE_END_ARGS()

	virtual ~SNavigationToolOutTime() override {}

	void Construct(const FArguments& InArgs
		, const FNavigationToolItemPtr& InItem
		, const TSharedRef<INavigationToolView>& InView
		, const TSharedRef<SNavigationToolTreeRow>& InRowWidget);

protected:
	IOutTimeExtension* GetOutTimeExtension() const;

	virtual FName GetStyleName() const override;

	virtual int32 GetFrameTimeValue() const override;

	virtual void OnFrameTimeValueCommitted(const int32 InNewValue, const ETextCommit::Type InCommitType) override;

	virtual FText GetTransactionText() const override;
};

}
