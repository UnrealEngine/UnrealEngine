// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "UObject/ObjectPtr.h"

class IPropertyHandle;
class UClass;

namespace verse
{
	class classifiable_subset;
}

class FClassifiableSubsetCustomization : public IPropertyTypeCustomization
{
public:
	FClassifiableSubsetCustomization(const UClass& InBaseType)
	: BaseType(&InBaseType)
	{
	}

	VERSEEDITOR_API virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	VERSEEDITOR_API virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

protected:
	TNonNullPtr<const UClass> BaseType;

private:
	static void PreElementsChange(verse::classifiable_subset* EditableClassifiableSubset);
	static void PostElementsChange(verse::classifiable_subset* EditableClassifiableSubset);
	void OnClassPicked(UClass* PickedClass);
	
	UClass* CurrentlyPickedClass = nullptr;
};