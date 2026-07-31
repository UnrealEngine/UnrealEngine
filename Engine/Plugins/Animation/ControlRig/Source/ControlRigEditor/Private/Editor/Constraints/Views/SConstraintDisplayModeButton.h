// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/Constraints/Data/EConstraintsDisplayMode.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::ControlRigEditor
{
class FConstraintsDisplayModeViewModel;

/** Filters the information displayed in the constraint edition widget. */
class SConstraintDisplayModeButton : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SConstraintDisplayModeButton) {}
		/** The mode in which the icon is rendered as "active". */
		SLATE_ARGUMENT(EConstraintsDisplayMode, DisplayedMode)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FConstraintsDisplayModeViewModel>& InModel);
	
private:
	
	/** Used to change the display mode */
	TSharedPtr<FConstraintsDisplayModeViewModel> ViewModel;
	
	/** The mode in which the icon is rendered as "active". */
	EConstraintsDisplayMode DisplayedMode;
	
	ECheckBoxState IsChecked() const;
	void OnButtonClicked(ECheckBoxState CheckBoxState);
};
}


