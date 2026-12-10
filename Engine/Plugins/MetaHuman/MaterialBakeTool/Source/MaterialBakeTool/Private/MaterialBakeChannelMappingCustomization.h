// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"

enum EMaterialProperty : int;

class IPropertyHandle;
class SWidget;
class UMaterialInterface;

namespace UE::MaterialBakeTool::Private
{
/**
 * Details panel layout for FMaterialBakeChannelMapping.
 *
 * A single-value source property (Roughness, Metallic, ...) has one value to route, so it shows a
 * single "Value written to Texture Channel" row instead of four R/G/B/A rows.
 *
 * The source property list only offers properties that can be baked, labeled with the names the
 * Material Editor shows for the entry's material. Properties the material doesn't use are grayed out.
 */
class FChannelMappingCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

private:
	/** The material whose pin names label the list, or null to use the names a new surface material shows. */
	const UMaterialInterface* GetNamingMaterial() const;

	FText GetSourceLabel() const;
	bool IsPropertyUsed(EMaterialProperty Property) const;
	TSharedRef<SWidget> MakeSourceOptionWidget(TSharedPtr<EMaterialProperty> Option) const;
	void OnSourceSelected(TSharedPtr<EMaterialProperty> Option, ESelectInfo::Type SelectInfo);

	TSharedPtr<IPropertyHandle> SourceHandle;

	/** The owning entry's Material, if the mapping is inside an entry. */
	TSharedPtr<IPropertyHandle> MaterialHandle;

	TArray<TSharedPtr<EMaterialProperty>> SourceOptions;
};
}
