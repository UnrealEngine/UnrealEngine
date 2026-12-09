// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Templates/SharedPointer.h"

// PropertyEditor
#include "IPropertyTypeCustomization.h"

class FDetailWidgetRow;
class IDetailChildrenBuilder;
class IPropertyHandle;

/**
 * Type customization for FCharacterMaterialEditDirectMapping.
 *
 * Replaces the MaterialParameter (FName) row with a combo box listing only the parameters exposed by the
 * materials of this entry's TargetMaterialSlots (each slot's material resolved from the owning config set's
 * ReferenceMeshes). All other members render with their default rows.
 *
 * A plain struct can't express this with meta=(GetOptions=...) because that resolves against the owning
 * UObject (the grouping object) with no knowledge of the array element being edited. A type customization has
 * the property handle, so it can read the element's TargetMaterialSlots and list those materials' parameters.
 */
class FCharacterMaterialEditDirectMappingCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	//~Begin IPropertyTypeCustomization interface
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	//~End IPropertyTypeCustomization interface
};
