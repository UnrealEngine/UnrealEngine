// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Templates/SharedPointer.h"

// PropertyEditor
#include "IPropertyTypeCustomization.h"

class FDetailWidgetRow;
class IDetailChildrenBuilder;
class IPropertyHandle;

/**
 * Type customization for FCharacterMaterialEditTextureSelectionMapping.
 *
 * Replaces each MaterialParameterNames (TArray<FName>) element with a combo box listing only the TEXTURE
 * parameters exposed by the materials of this entry's TargetMaterialSlots, mirroring how
 * FCharacterMaterialEditDirectMappingCustomization scopes its MaterialParameter combo. All other members --
 * including PropertyName, which keeps its config-level meta=(GetOptions=...) -- render with their default
 * rows.
 *
 * A plain struct can't scope MaterialParameterNames with meta=(GetOptions=...) because that resolves against
 * the owning UObject (the grouping object) with no knowledge of the element's TargetMaterialSlots. A type
 * customization has the property handle, so it can read this element's slots and list those materials'
 * texture parameters.
 */
class FCharacterMaterialEditTextureSelectionMappingCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	//~Begin IPropertyTypeCustomization interface
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	//~End IPropertyTypeCustomization interface
};
