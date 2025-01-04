// Copyright Epic Games, Inc. All Rights Reserved.

#include "ActorModifierEditorModule.h"

#include "ActorModifierTypes.h"
#include "Customizations/ActorModifierEditorAnchorAlignmentPropertyTypeCustomization.h"
#include "PropertyEditorModule.h"
#include "Styles/ActorModifierEditorStyle.h"

#define LOCTEXT_NAMESPACE "ActorModifierEditorModule"

IMPLEMENT_MODULE(FActorModifierEditorModule, ActorModifierEditor)

void FActorModifierEditorModule::StartupModule()
{
	FActorModifierEditorStyle::Get();
	
	FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));

	PropertyModule.RegisterCustomPropertyTypeLayout(FActorModifierAnchorAlignment::StaticStruct()->GetFName()
	, FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FActorModifierEditorAnchorAlignmentPropertyTypeCustomization::MakeInstance));
}

void FActorModifierEditorModule::ShutdownModule()
{
	if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
	{
		PropertyModule->UnregisterCustomPropertyTypeLayout(FActorModifierAnchorAlignment::StaticStruct()->GetFName());
	}
}

#undef LOCTEXT_NAMESPACE
    
