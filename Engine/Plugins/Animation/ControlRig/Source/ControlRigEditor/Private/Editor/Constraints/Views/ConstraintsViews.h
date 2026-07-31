// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Creation/DuplicateConstraintNotificationView.h"
#include "Editor/Constraints/ViewModels/ConstraintsViewModels.h"
#include "Framework/Commands/UICommandList.h"
#include "Picking/SocketPickingView.h"
#include "SConstraintsEdition.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

namespace UE::ControlRigEditor
{
/** Holds the views for the constraints editor, which display notifications, dialogs, etc. requested by the view models. */
struct FConstraintsViews
{
	/** The widget for editing the list of constraints, shown in the Constraints tab. */
	const TSharedRef<SConstraintsEdition> ConstraintsEditionWidget;

	/** Shows a toaster when the user attempts to create a duplicate constraint. */
	const TSharedRef<FDuplicateConstraintNotificationView> DuplicateConstraintNotificationView;

	/** Opens the socket chooser when the actor-picking view model requests it. */
	const TSharedRef<FSocketPickingView> SocketPickingView;

	FConstraintsViews(const FConstraintsViewModels& InViewModels, const TSharedRef<FUICommandList>& InCommandList)
		: ConstraintsEditionWidget(SNew(SConstraintsEdition, InViewModels, InCommandList))
		, DuplicateConstraintNotificationView(MakeShared<FDuplicateConstraintNotificationView>(InViewModels.CreationViewModel, InViewModels.ListViewModel))
		, SocketPickingView(MakeShared<FSocketPickingView>(InViewModels.ActorPickingViewModel))
	{}
};
}
