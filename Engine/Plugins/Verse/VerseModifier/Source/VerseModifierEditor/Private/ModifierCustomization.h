// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Templates/SubclassOf.h"
#include "VerseModifierEditorModule.h"

class SWidget;
class UClass;
class UVerseModifierStackImpl;

class FModifierCustomization : public IPropertyTypeCustomization
{
public:
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

	// Make a picker to choose a modifier verse subclass for a modifier stack backed by InImplClass.
	//
	// Dispatches to the picker factory registered for InImplClass on FVerseModifierEditorModule (see
	// RegisterModifierPickerFactory). This is the single site where the impl-specific picker widget can
	// be wrapped uniformly for all impl types. If no factory is registered (or InImplClass is null), a
	// placeholder widget is returned so the surrounding stack UI still builds.
	static TSharedRef<SWidget> MakeModifierPicker(TSubclassOf<UVerseModifierStackImpl> InImplClass, FOnModifierClassPicked OnModifierClassPicked);
};
