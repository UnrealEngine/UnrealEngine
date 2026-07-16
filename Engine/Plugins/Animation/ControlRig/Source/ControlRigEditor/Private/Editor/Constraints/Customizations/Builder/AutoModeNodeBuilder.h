// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/Constraints/Data/EConstraintSelectionAutoMode.h"
#include "IDetailCustomNodeBuilder.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FDetailWidgetRow;

namespace UE::ControlRigEditor
{
class FConstraintsAutoModeViewModel;

/**
 * Adds a single row of auto-mode icon buttons (one per auto mode), behaving like radio buttons. Mirrors
 * FTransformConstraintTypeCustomization.
 *
 * Reads and writes the active mode through the auto mode view model (which persists it and broadcasts the change). It is
 * a node builder so it can be added to a category by an IDetailCustomization.
 */
class FAutoModeNodeBuilder : public IDetailCustomNodeBuilder, public TSharedFromThis<FAutoModeNodeBuilder>
{
public:

	explicit FAutoModeNodeBuilder(const TSharedRef<FConstraintsAutoModeViewModel>& InAutoModeViewModel);

	//~ Begin IDetailCustomNodeBuilder Interface
	virtual void GenerateHeaderRowContent(FDetailWidgetRow& WidgetRow) override;
	virtual FName GetName() const override;
	//~ End IDetailCustomNodeBuilder Interface

private:

	/** Source of the active auto mode; the buttons read and write it through this. */
	TSharedRef<FConstraintsAutoModeViewModel> AutoModeViewModel;

	/** Reads the active auto mode. */
	EConstraintSelectionAutoMode GetActiveMode() const;

	/** Sets the picked auto mode through the view model. */
	void OnModeChanged(EConstraintSelectionAutoMode InMode);
};
}
