// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/Constraints/Data/EConstraintSelectionAutoMode.h"
#include "Templates/UnrealTemplate.h"

namespace UE::ControlRigEditor
{
/** Knows which constraint creation selection auto mode is active. The value is persisted in the edit mode settings. */
class FConstraintsAutoModeViewModel : public FNoncopyable
{
public:

	FConstraintsAutoModeViewModel();

	/** Sets and persists the new auto mode, then broadcasts OnAutoModeChanged. */
	void SetAutoMode(EConstraintSelectionAutoMode InNewMode);

	/** Toggles the auto mode between Cycle and None. */
	void ToggleCycle();

	/** @return The active auto mode. */
	EConstraintSelectionAutoMode GetAutoMode() const { return AutoMode; }

	/** @return Whether InMode is the active auto mode. */
	bool IsAutoMode(EConstraintSelectionAutoMode InMode) const { return AutoMode == InMode; }

	/** Invoked when the auto mode changes. */
	FSimpleMulticastDelegate& OnAutoModeChanged() { return OnAutoModeChangedDelegate; }

private:

	/** The current auto mode. */
	EConstraintSelectionAutoMode AutoMode;

	/** Invoked when the auto mode changes. */
	FSimpleMulticastDelegate OnAutoModeChangedDelegate;
};
}
