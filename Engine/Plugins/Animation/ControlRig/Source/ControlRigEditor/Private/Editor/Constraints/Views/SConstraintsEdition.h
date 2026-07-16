// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::ControlRigEditor
{
class FConstraintsDisplayModeViewModel;
struct FConstraintsViewModels;

/** Root widget for editing and viewing constraints in the constraints window. */
class SConstraintsEdition : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SConstraintsEdition){}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const FConstraintsViewModels& InViewModels);

private:

	/** Determines which widgets are displayed. */
	TSharedPtr<FConstraintsDisplayModeViewModel> DisplayModeViewModel;

	TSharedRef<SWidget> MakeTabArea();
};
}


