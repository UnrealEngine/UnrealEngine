// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolTime.h"
#include "Sequencer.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/NavigationToolStyle.h"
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
		|| !WeakRowWidget.IsValid())
	{
		return;
	}

	ChildSlot
	[
		SNew(SSpinBox<double>)
		.Justification(ETextJustify::Center)
		.Style(&FNavigationToolStyle::Get().GetWidgetStyle<FSpinBoxStyle>(GetStyleName()))
		.TypeInterface(GetNumericTypeInterface())
		.Value(this, &SNavigationToolTime::GetFrameTimeValue)
		.OnValueChanged(this, &SNavigationToolTime::OnFrameTimeValueChanged)
		.OnValueCommitted(this, &SNavigationToolTime::OnFrameTimeValueCommitted)
		.OnBeginSliderMovement(this, &SNavigationToolTime::OnBeginSliderMovement)
		.OnEndSliderMovement(this, &SNavigationToolTime::OnEndSliderMovement)
		.Delta(this, &SNavigationToolTime::GetDisplayRateDeltaFrameCount)
	];
}

bool SNavigationToolTime::IsReadOnly() const
{
	return bIsReadOnly;
}

void SNavigationToolTime::SetIsReadOnly(const bool bInIsReadOnly)
{
	bIsReadOnly = bInIsReadOnly;
}

FName SNavigationToolTime::GetStyleName() const
{
	return TEXT("SpinBox");
}

void SNavigationToolTime::OnFrameTimeValueChanged(const double InNewValue)
{
	if (!bIsReadOnly)
	{
		OnFrameTimeValueCommitted(InNewValue, ETextCommit::Default);
	}
}

void SNavigationToolTime::OnFrameTimeValueCommitted(const double InNewValue, const ETextCommit::Type InCommitType)
{
}

void SNavigationToolTime::OnBeginSliderMovement()
{
	if (!bIsReadOnly && !UndoTransaction.IsValid())
	{
		UndoTransaction = MakeUnique<FScopedTransaction>(GetTransactionText());
	}
}

void SNavigationToolTime::OnEndSliderMovement(const double InNewValue)
{
	UndoTransaction.Reset();
}

TSharedPtr<INumericTypeInterface<double>> SNavigationToolTime::GetNumericTypeInterface() const
{
	if (const TSharedPtr<ISequencer> Sequencer = GetSequencer())
	{
		return Sequencer->GetNumericTypeInterface(ENumericIntent::Position);
	}
	return nullptr;
}

double SNavigationToolTime::GetDisplayRateDeltaFrameCount() const
{
	if (const TSharedPtr<FSequencer> Sequencer = StaticCastSharedPtr<FSequencer>(GetSequencer()))
	{
		return Sequencer->GetDisplayRateDeltaFrameCount();
	}
	return 0.;
}

TSharedPtr<ISequencer> SNavigationToolTime::GetSequencer() const
{
	if (const TSharedPtr<INavigationToolView> View = WeakView.Pin())
	{
		return View->GetSequencer();
	}
	return nullptr;
}

}

#undef LOCTEXT_NAMESPACE
