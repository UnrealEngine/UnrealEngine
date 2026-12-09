// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EntityReferenceCustomization.h"
#include "PropertyEditorModule.h"

class FOptionalEntityIdentifier : public IPropertyTypeIdentifier
{
public:
	virtual bool IsPropertyTypeCustomized(const IPropertyHandle& PropertyHandle) const override;
};

/**
 * Property Customization for handling FOptionalProperty type that contains a verse::entity
 */
class FOptionalEntityCustomization : public FEntityReferenceCustomization
{
public:

	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	virtual ~FOptionalEntityCustomization() override = default;

private:

	using Super = FEntityReferenceCustomization;

	TSharedPtr<IPropertyHandle> OptionalPropertyHandle;

	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

	virtual FText GetPropertyName() const override;

	// If the optional is unset, return "Set to Value"
	virtual FText GetPropertyValueName() const override;

	// If the optional is unset, return "None"
	virtual FText GetPropertyValueName_Tooltip() const override;

	virtual void SetEntityReference(verse::entity* Entity) override;
};

