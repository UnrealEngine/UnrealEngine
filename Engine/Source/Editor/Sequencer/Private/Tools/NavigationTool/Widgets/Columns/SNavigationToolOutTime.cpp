// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolOutTime.h"
#include "ScopedTransaction.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"

#define LOCTEXT_NAMESPACE "SNavigationToolOutTime"

namespace UE::Sequencer::NavigationTool
{

void SNavigationToolOutTime::Construct(const FArguments& InArgs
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
		|| !WeakItem.Pin()->IsA<IOutTimeExtension>())
	{
		return;
	}

	SNavigationToolTime::Construct(SNavigationToolTime::FArguments(), InItem, InView, InRowWidget);
}

IOutTimeExtension* SNavigationToolOutTime::GetOutTimeExtension() const
{
	return WeakItem.IsValid() ? WeakItem.Pin()->CastTo<IOutTimeExtension>() : nullptr;
}

FName SNavigationToolOutTime::GetStyleName() const
{
	return TEXT("Sequencer.NavigationTool.OutTime.SpinBox");
}

double SNavigationToolOutTime::GetFrameTimeValue() const
{
	if (const IOutTimeExtension* const OutTimeExtension = GetOutTimeExtension())
	{
		return OutTimeExtension->GetOutTime().Value;
	}
	return 0;
}

void SNavigationToolOutTime::OnFrameTimeValueCommitted(const double InNewValue, const ETextCommit::Type InCommitType)
{
	IOutTimeExtension* const OutTimeExtension = GetOutTimeExtension();
	if (!OutTimeExtension)
	{
		return;
	}

	const bool bShouldTransact = !UndoTransaction.IsValid() && (InCommitType == ETextCommit::OnEnter);
	const FScopedTransaction Transaction(GetTransactionText(), bShouldTransact);

	return OutTimeExtension->SetOutTime(static_cast<int32>(InNewValue));
}

FText SNavigationToolOutTime::GetTransactionText() const
{
	return LOCTEXT("SetOutTimeTransaction", "Set Out Time");
}

}

#undef LOCTEXT_NAMESPACE
