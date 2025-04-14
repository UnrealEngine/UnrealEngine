// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolInTime.h"
#include "ScopedTransaction.h"
#include "Tools/NavigationTool/Extensions/IInTimeExtension.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"

#define LOCTEXT_NAMESPACE "SNavigationToolInTime"

namespace UE::Sequencer::NavigationTool
{

void SNavigationToolInTime::Construct(const FArguments& InArgs
	, const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InView
	, const TSharedRef<SNavigationToolTreeRow>& InRowWidget)
{
	WeakItem = InItem;
	WeakView = InView;
	WeakRowWidget = InRowWidget;

	if (!WeakItem.IsValid()
		|| !WeakView.IsValid()
		|| !WeakRowWidget.IsValid()
		|| !WeakItem.Pin()->IsA<IInTimeExtension>())
	{
		return;
	}

	SNavigationToolTime::Construct(SNavigationToolTime::FArguments(), InItem, InView, InRowWidget);
}

IInTimeExtension* SNavigationToolInTime::GetInTimeExtension() const
{
	return WeakItem.IsValid() ? WeakItem.Pin()->CastTo<IInTimeExtension>() : nullptr;
}

FName SNavigationToolInTime::GetStyleName() const
{
	return TEXT("Sequencer.NavigationTool.InTime.SpinBox");
}

double SNavigationToolInTime::GetFrameTimeValue() const
{
	if (const IInTimeExtension* const InTimeExtension = GetInTimeExtension())
	{
		return InTimeExtension->GetInTime().Value;
	}
	return 0;
}

void SNavigationToolInTime::OnFrameTimeValueCommitted(const double InNewValue, const ETextCommit::Type InCommitType)
{
	IInTimeExtension* const InTimeExtension = GetInTimeExtension();
	if (!InTimeExtension)
	{
		return;
	}

	const bool bShouldTransact = !UndoTransaction.IsValid() && (InCommitType == ETextCommit::OnEnter);
	const FScopedTransaction Transaction(GetTransactionText(), bShouldTransact);

	return InTimeExtension->SetInTime(static_cast<int32>(InNewValue));
}

FText SNavigationToolInTime::GetTransactionText() const
{
	return LOCTEXT("SetInTimeTransaction", "Set In Time");
}

}

#undef LOCTEXT_NAMESPACE
