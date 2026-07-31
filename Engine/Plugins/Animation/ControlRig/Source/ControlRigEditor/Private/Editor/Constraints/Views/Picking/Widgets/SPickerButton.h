// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/SlateDelegates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::ControlRigEditor
{
/** Small icon button used by the constraint target pickers to set the target(s) from the current selection. */
class SPickerButton : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SPickerButton) {}
		/** Invoked when the button is clicked. */
		SLATE_EVENT(FOnClicked, OnClicked)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
};
}
