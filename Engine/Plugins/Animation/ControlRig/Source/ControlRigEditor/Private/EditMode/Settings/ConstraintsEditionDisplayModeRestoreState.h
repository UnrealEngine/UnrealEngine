// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BakingAnimationKeySettings.h"
#include "Editor/Constraints/Data/EConstraintSelectionAutoMode.h"
#include "Editor/Constraints/Data/EConstraintsDisplayMode.h"
#include "ConstraintsEditionDisplayModeRestoreState.generated.h"

/** Saves latent info for the constraints edition widget. */
USTRUCT()
struct FControlRig_ConstraintsEditionRestoreState
{
	GENERATED_BODY()

	/** The UI that the user had set as active last. */
	UPROPERTY()
	EControlRigEditor_ConstraintsDisplayMode LastDisplayMode = EControlRigEditor_ConstraintsDisplayMode::All;

	/** The selection auto mode the user had set last. */
	UPROPERTY()
	EControlRigEditor_ConstraintSelectionAutoMode LastAutoMode = EControlRigEditor_ConstraintSelectionAutoMode::AutoChild;

	/** The bake settings the user last used in the bake constraints dialog. */
	UPROPERTY()
	FBakingAnimationKeySettings BakeSettings;

	/** The bake settings the user last used for a quick bake from the constraint list context menu. */
	UPROPERTY()
	FBakingAnimationKeySettings QuickBakeSettings;
};