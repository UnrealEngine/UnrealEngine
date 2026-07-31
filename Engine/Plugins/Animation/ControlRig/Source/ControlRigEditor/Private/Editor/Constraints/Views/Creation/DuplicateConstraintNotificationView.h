// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::ControlRigEditor
{
class FConstraintCreationViewModel;
class FConstraintsListViewModel;
struct FDuplicateConstraintWarning;

/** Shows a slate notification when the user attempts to create a constraint that already exists on the child. */
class FDuplicateConstraintNotificationView : public FNoncopyable
{
public:

	FDuplicateConstraintNotificationView(
		const TSharedRef<FConstraintCreationViewModel>& InCreationViewModel,
		const TSharedRef<FConstraintsListViewModel>& InListViewModel
		);
	~FDuplicateConstraintNotificationView();

private:

	const TSharedRef<FConstraintCreationViewModel> CreationViewModel;

	/** The list the "Select" button selects the conflicting constraint in (revealing it via the show filter if needed). */
	const TSharedRef<FConstraintsListViewModel> ListViewModel;

	/** Displays the "Constraint already exists" toaster for the rejected constraint described by InWarning. */
	void OnDuplicateConstraintAttempted(const FDuplicateConstraintWarning& InWarning) const;
};
}
