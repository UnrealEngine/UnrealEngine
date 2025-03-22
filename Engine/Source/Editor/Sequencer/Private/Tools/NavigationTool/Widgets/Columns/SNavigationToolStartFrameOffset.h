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

class SNavigationToolStartFrameOffset : public SCompoundWidget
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
	int32 GetValue() const;
	void OnValueChanged(const int32 InNewValue);
	void OnValueCommitted(const int32 InNewValue, const ETextCommit::Type InCommitType);
	void OnBeginSliderMovement();
	void OnEndSliderMovement(const int32 InNewValue);

	FText GetTransactionText() const;

	FNavigationToolItemWeakPtr WeakItem;

	TWeakPtr<INavigationToolView> WeakView;

	TWeakPtr<SNavigationToolTreeRow> WeakRowWidget;

	TUniquePtr<FScopedTransaction> UndoTransaction;
};

}
