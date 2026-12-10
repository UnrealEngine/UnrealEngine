// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModifierCustomization.h"

#include "DetailWidgetRow.h"
#include "PropertyHandle.h"
#include "VerseModifierEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ModifierCustomization"

void FModifierCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	HeaderRow.NameContent()
	[
		PropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		SNullWidget::NullWidget
	];
}

void FModifierCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
}

TSharedRef<SWidget> FModifierCustomization::MakeModifierPicker(TSubclassOf<UVerseModifierStackImpl> InImplClass, FOnModifierClassPicked OnModifierClassPicked)
{
	// Dispatch to the picker factory registered for this stack's implementation class. This is the
	// single choke point for building the picker, so any common wrapping of the impl-specific widget
	// (styling, headers, etc.) can be added here once for all impl types.
	if (FVerseModifierEditorModule* Module = FModuleManager::GetModulePtr<FVerseModifierEditorModule>("VerseModifierEditor"))
	{
		FOnGetModifierPicker Factory = Module->FindModifierPickerFactory(InImplClass);
		if (Factory.IsBound())
		{
			return Factory.Execute(OnModifierClassPicked);
		}
	}

	// No factory registered for this impl type - return a placeholder so the calling menu still opens.
	return SNew(STextBlock)
		.Text(LOCTEXT("ModifierPickerStub", "No modifier picker registered for this stack type"));
}

#undef LOCTEXT_NAMESPACE
