// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ScopedTransaction.h"
#include "Templates/UniquePtr.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Sequencer::NavigationTool
{

class INavigationToolView;
class SNavigationToolTreeRow;

class SNavigationToolTime : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigationToolTime) {}
	SLATE_END_ARGS()

	virtual ~SNavigationToolTime() override {}

	void Construct(const FArguments& InArgs
		, const FNavigationToolItemPtr& InItem
		, const TSharedRef<INavigationToolView>& InView
		, const TSharedRef<SNavigationToolTreeRow>& InRowWidget);

protected:
	virtual FName GetStyleName() const;

	virtual int32 GetFrameTimeValue() const = 0;

	virtual void OnFrameTimeValueChanged(const int32 InNewValue);
	virtual void OnFrameTimeValueCommitted(const int32 InNewValue, const ETextCommit::Type InCommitType) = 0;

	virtual void OnBeginSliderMovement();
	virtual void OnEndSliderMovement(const int32 InNewValue);

	virtual FText GetTransactionText() const = 0;

	FNavigationToolItemWeakPtr WeakItem;

	TWeakPtr<INavigationToolView> WeakView;

	TWeakPtr<SNavigationToolTreeRow> WeakRowWidget;

	TUniquePtr<FScopedTransaction> UndoTransaction;
};

}
