// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolTime.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"
#include "Widgets/Input/SSpinBox.h"

#define LOCTEXT_NAMESPACE "SNavigationToolTime"

namespace UE::Sequencer::NavigationTool
{

void SNavigationToolTime::Construct(const FArguments& InArgs
	, const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InView
	, const TSharedRef<SNavigationToolTreeRow>& InRowWidget)
{
	WeakItem = InItem;
	WeakView = InView;
	WeakRowWidget = InRowWidget;

	if (!WeakItem.IsValid()
		|| !WeakView.IsValid()
		|| !WeakItem.Pin()->IsA<IInTimeExtension>())
	{
		return;
	}

	ChildSlot
	[
		SNew(SSpinBox<int32>)
		.Justification(ETextJustify::Center)
		.Style(&FAppStyle::GetWidgetStyle<FSpinBoxStyle>(GetStyleName()))
		.Value(this, &SNavigationToolTime::GetFrameTimeValue)
		.OnValueChanged(this, &SNavigationToolTime::OnFrameTimeValueChanged)
		.OnValueCommitted(this, &SNavigationToolTime::OnFrameTimeValueCommitted)
		.OnBeginSliderMovement(this, &SNavigationToolTime::OnBeginSliderMovement)
		.OnEndSliderMovement(this, &SNavigationToolTime::OnEndSliderMovement)
	];
}

FName SNavigationToolTime::GetStyleName() const
{
	return TEXT("Sequencer.NavigationTool.SpinBox");
}

void SNavigationToolTime::OnFrameTimeValueChanged(const int32 InNewValue)
{
	OnFrameTimeValueCommitted(InNewValue, ETextCommit::Default);
}

void SNavigationToolTime::OnBeginSliderMovement()
{
	if (!UndoTransaction.IsValid())
	{
		UndoTransaction = MakeUnique<FScopedTransaction>(GetTransactionText());
	}
}

void SNavigationToolTime::OnEndSliderMovement(const int32 InNewValue)
{
	UndoTransaction.Reset();
}

}

#undef LOCTEXT_NAMESPACE
