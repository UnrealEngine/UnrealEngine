// Copyright Epic Games, Inc. All Rights Reserved.

#include "DuplicateConstraintNotificationView.h"

#include "Editor/Constraints/Data/DuplicateConstraintWarning.h"
#include "Editor/Constraints/ViewModels/ConstraintsDisplayModeViewModel.h"
#include "Editor/Constraints/ViewModels/Creation/ConstraintCreationViewModel.h"
#include "Editor/Constraints/ViewModels/List/ConstraintsListViewModel.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "FDuplicateConstraintNotificationView"

namespace UE::ControlRigEditor
{
namespace DuplicateConstraintNotificationDetail
{
// Builds the toaster's "Select" button: it reveals the constraint list (switching the display mode to All if it is
// hidden) and selects InConstraintToSelect in it.
static FNotificationButtonInfo MakeSelectButton(
	const TSharedRef<FConstraintsDisplayModeViewModel>& InDisplayModeViewModel,
	const TSharedRef<FConstraintsListViewModel>& InListViewModel,
	const TWeakObjectPtr<UTickableConstraint>& InConstraintToSelect
	)
{
	FSimpleDelegate OnSelect = FSimpleDelegate::CreateLambda([InDisplayModeViewModel, InListViewModel, InConstraintToSelect]
	{
		// The selection is invisible unless the list panel is on screen, so reveal it first when the user has it hidden.
		if (!InDisplayModeViewModel->ShouldShowViewConstraints())
		{
			InDisplayModeViewModel->SetDisplayMode(EConstraintsDisplayMode::All);
		}

		InListViewModel->SelectItem(InConstraintToSelect.Get());
	});

	return FNotificationButtonInfo(
		LOCTEXT("SelectButton", "Select"),
		LOCTEXT("SelectButtonTooltip", "Select the conflicting constraint in the list"),
		MoveTemp(OnSelect),
		SNotificationItem::CS_None
		);
}
}

FDuplicateConstraintNotificationView::FDuplicateConstraintNotificationView(
	const TSharedRef<FConstraintCreationViewModel>& InCreationViewModel,
	const TSharedRef<FConstraintsDisplayModeViewModel>& InDisplayModeViewModel,
	const TSharedRef<FConstraintsListViewModel>& InListViewModel
	)
	: CreationViewModel(InCreationViewModel)
	, DisplayModeViewModel(InDisplayModeViewModel)
	, ListViewModel(InListViewModel)
{
	CreationViewModel->OnDuplicateConstraintAttempted().AddRaw(this, &FDuplicateConstraintNotificationView::OnDuplicateConstraintAttempted);
}

FDuplicateConstraintNotificationView::~FDuplicateConstraintNotificationView()
{
	CreationViewModel->OnDuplicateConstraintAttempted().RemoveAll(this);
}

void FDuplicateConstraintNotificationView::OnDuplicateConstraintAttempted(const FDuplicateConstraintWarning& InWarning) const
{
	const FText TypeText = StaticEnum<ETransformConstraintType>()->GetDisplayNameTextByValue(static_cast<int64>(InWarning.ConstraintType));

	FNotificationInfo Info(LOCTEXT("DuplicateTitle", "Constraint already exists"));
	Info.SubText = FText::Format(LOCTEXT("DuplicateSubText", "Child {0} already has a constraint of type {1}"), InWarning.ChildLabel, TypeText);
	Info.Image = FAppStyle::GetBrush(TEXT("MessageLog.Warning"));
	Info.ExpireDuration = 5.0f;

	// Let the user jump to the conflicting constraint; the button reveals the list if it is currently hidden.
	Info.ButtonDetails.Add(DuplicateConstraintNotificationDetail::MakeSelectButton(DisplayModeViewModel, ListViewModel, InWarning.ConflictingConstraint));

	FSlateNotificationManager::Get().AddNotification(Info);
}
}

#undef LOCTEXT_NAMESPACE
