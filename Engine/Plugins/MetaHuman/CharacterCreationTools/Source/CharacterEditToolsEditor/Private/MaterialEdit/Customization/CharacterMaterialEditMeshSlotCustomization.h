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
 * Type customization for FCharacterMaterialMeshSlot.
 *
 * Replaces the MaterialSlotName (FName) row with a combo box that lists only the material slots of the mesh
 * chosen in the sibling MeshName (resolved from the owning UCharacterMaterialEditConfigSet's ReferenceMeshes).
 * The MeshName row keeps its default widget (its own GetOptions lists the config set's mesh names).
 *
 * A plain struct can't express this with meta=(GetOptions=...) because that resolves against the owning
 * UObject, which can't see the sibling MeshName of the element being edited. A type customization has the
 * property handle, so it can read MeshName and list that mesh's slots.
 */
class FCharacterMaterialEditMeshSlotCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	//~Begin IPropertyTypeCustomization interface
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	//~End IPropertyTypeCustomization interface
};
