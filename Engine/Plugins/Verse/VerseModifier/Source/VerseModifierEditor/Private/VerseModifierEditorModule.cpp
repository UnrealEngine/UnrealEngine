// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseModifierEditorModule.h"

#include "ModifierStackCustomization.h"
#include "ModifierStackEntryCustomization.h"
#include "PropertyEditorModule.h"
#include "VerseModifierStack.h"
#include "VerseModifierStackEntry.h"
#include "VerseModifierStackImpl.h"
#include "Modules/ModuleManager.h"

void FVerseModifierEditorModule::StartupModule()
{
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	// Generic details customization for modifier_stack(t). 
	// Implementation may need to be changed when verse class information includes implementers of parametric interfaces
	ModifierStackClassName = verse::modifier_stack::StaticClass()->GetFName();
	PropertyModule.RegisterCustomPropertyTypeLayout(ModifierStackClassName,
		FOnGetPropertyTypeCustomizationInstance::CreateLambda([] { return MakeShared<FModifierStackCustomization>(); }));
	ModifierStackEntryClassName = verse::modifier_stack_entry::StaticClass()->GetFName();
	PropertyModule.RegisterCustomPropertyTypeLayout(ModifierStackEntryClassName,
		FOnGetPropertyTypeCustomizationInstance::CreateLambda([] { return MakeShared<FModifierStackEntryCustomization>(); }));
}

void FVerseModifierEditorModule::ShutdownModule()
{
	if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
	{
		PropertyModule->UnregisterCustomPropertyTypeLayout(ModifierStackClassName);
		PropertyModule->UnregisterCustomPropertyTypeLayout(ModifierStackEntryClassName);
	}
}

void FVerseModifierEditorModule::RegisterModifierPickerFactory(TSubclassOf<UVerseModifierStackImpl> InImplClass, FOnGetModifierPicker InFactory)
{
	if (InImplClass != nullptr)
	{
		ImplClassToPickerFactory.Add(InImplClass, MoveTemp(InFactory));
	}
}

void FVerseModifierEditorModule::UnregisterModifierPickerFactory(UClass* InImplClass)
{
	if (InImplClass != nullptr)
	{
		ImplClassToPickerFactory.Remove(InImplClass);
	}
}

FOnGetModifierPicker FVerseModifierEditorModule::FindModifierPickerFactory(TSubclassOf<UVerseModifierStackImpl> InImplClass) const
{
	const UClass* StopClass = UVerseModifierStackImpl::StaticClass();
	for (UClass* Class = InImplClass; Class != nullptr; Class = Class->GetSuperClass())
	{
		if (const FOnGetModifierPicker* Found = ImplClassToPickerFactory.Find(Class))
		{
			return *Found;
		}

		// Modifier picker factories are keyed by modifier stack impl subclass; there is nothing useful
		// to find above the abstract base, so stop before walking into UObject.
		if (Class == StopClass)
		{
			break;
		}
	}

	return FOnGetModifierPicker();
}

IMPLEMENT_MODULE(FVerseModifierEditorModule, VerseModifierEditor);
