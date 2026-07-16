// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/Constraints/Data/EConstraintsDisplayMode.h"
#include "Templates/UnrealTemplate.h"

namespace UE::ControlRigEditor
{
/** Knows which display mode is active in SConstraintsEdition. */
class FConstraintsDisplayModeViewModel : public FNoncopyable
{
public:
	
	FConstraintsDisplayModeViewModel();
	
	/** Sets the new display mode. */
	void SetDisplayMode(EConstraintsDisplayMode InNewMode);
	
	/** @return The active display mode. */
	EConstraintsDisplayMode GetDisplayMode() const { return DisplayMode; }
	
	/** @return Whether the UI for creating constraints should be shown. */
	bool ShouldShowCreateConstraints() const { return DisplayMode == EControlRigEditor_ConstraintsDisplayMode::CreateConstrains || DisplayMode == EControlRigEditor_ConstraintsDisplayMode::All; }
	/** @return Whether the UI for viewing constraints should be shown. */
	bool ShouldShowViewConstraints() const { return DisplayMode == EControlRigEditor_ConstraintsDisplayMode::ViewConstraints || DisplayMode == EControlRigEditor_ConstraintsDisplayMode::All; }
	
	/** Invoked when the display mode changes. */
	FSimpleMulticastDelegate& OnDisplayModeChanged() { return OnDisplayModeChangedDelegate; }
	
private:
	
	/** The current display mode. */
	EConstraintsDisplayMode DisplayMode;
	
	/** Invoked when the display mode changes. */
	FSimpleMulticastDelegate OnDisplayModeChangedDelegate;
};
}

