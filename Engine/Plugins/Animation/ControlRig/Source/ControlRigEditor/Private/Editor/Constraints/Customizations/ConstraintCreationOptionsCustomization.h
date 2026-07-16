// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "Templates/SharedPointer.h"

class IDetailLayoutBuilder;

namespace UE::ControlRigEditor
{
class FConstraintsAutoModeViewModel;

/**
 * Customizes UControlRig_ConstraintCreationMainOptionsObject so that the constraint Type property is displayed
 * as a single row of icon buttons (see FTransformConstraintTypeCustomization) instead of the default enum
 * drop-down, and injects the auto mode buttons (driven by the auto mode view model).
 *
 * This is registered as an instanced layout on a specific IDetailsView so it only affects that view, leaving
 * other panels that may display the object untouched.
 */
class FConstraintCreationOptionsCustomization : public IDetailCustomization
{
public:

	static TSharedRef<IDetailCustomization> MakeInstance(TSharedRef<FConstraintsAutoModeViewModel> InAutoModeViewModel);

	explicit FConstraintCreationOptionsCustomization(const TSharedRef<FConstraintsAutoModeViewModel>& InAutoModeViewModel);

	//~ Begin IDetailCustomization Interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	//~ End IDetailCustomization Interface

private:

	/** Drives the injected auto mode buttons. */
	TSharedRef<FConstraintsAutoModeViewModel> AutoModeViewModel;
};
}