// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BakingAnimationKeySettings.h"
#include "Editor/Constraints/Data/EConstraintSelectionAutoMode.h"
#include "ConstraintsEditionDisplayModeRestoreState.generated.h"

/** Saves latent info for the constraints edition widget. */
USTRUCT()
struct FControlRig_ConstraintsEditionRestoreState
{
	GENERATED_BODY()

	/** The selection auto mode the user had set last. */
	UPROPERTY()
	EControlRigEditor_ConstraintSelectionAutoMode LastAutoMode = EControlRigEditor_ConstraintSelectionAutoMode::None;

	/** The bake settings the user last used in the bake constraints dialog. */
	UPROPERTY()
	FBakingAnimationKeySettings BakeSettings;

	/** The bake settings the user last used for a quick bake from the constraint list context menu. */
	UPROPERTY()
	FBakingAnimationKeySettings QuickBakeSettings;

	/** Fraction of the constraints edition widget's height the creation form took up last. */
	UPROPERTY()
	float CreationFormHeightFraction = 0.6f;

	/** Fraction of the constraints edition widget's height the active constraints list took up last. */
	UPROPERTY()
	float ConstraintListHeightFraction = 0.4f;
};