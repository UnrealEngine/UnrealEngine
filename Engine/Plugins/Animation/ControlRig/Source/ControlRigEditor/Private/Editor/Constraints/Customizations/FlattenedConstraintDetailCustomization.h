// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "Templates/SharedPointer.h"

class IDetailLayoutBuilder;

namespace UE::ControlRigEditor
{
/**
 * Flattens a constraint's details so that every editable property is displayed under a single
 * "Constraint Options" category, instead of the per-property categories (Offset, Axis Filter, ...)
 * declared on UTickableTransformConstraint and its subclasses.
 *
 * This is registered as an instanced layout on a specific IDetailsView so it only affects that view,
 * leaving the engine class metadata - and any other panel that displays constraints - untouched.
 */
class FFlattenedConstraintDetailCustomization : public IDetailCustomization
{
public:
	
	static TSharedRef<IDetailCustomization> MakeInstance();

	//~ Begin IDetailCustomization Interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	//~ End IDetailCustomization Interface
};
}