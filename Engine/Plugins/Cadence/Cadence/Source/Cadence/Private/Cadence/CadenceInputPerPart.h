// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UInputAction;

/**
 * cadence.Input.PerPartActions: whether Action's sub-step parts are raised one by one, as the owner raised them, where
 * cadence.VariableFrame.SubStepWeightLevels would raise a level action as its time-weighted mean over the frame. For an action whose
 * value is absolute while it is active and zero otherwise, such as a pointer's screen position: a mean with zero is a value it never had.
 */
CADENCE_API bool CadenceIsPerPartAction(const UInputAction* Action);
